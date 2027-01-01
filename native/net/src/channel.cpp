#include "channel.h"

#include <stdlib.h>
#include <string.h>

namespace iln {
namespace {

enum : uint8_t { SLOT_FREE, SLOT_OUT, SLOT_LOST, SLOT_DONE };
enum : uint8_t { RECORD_FREE, RECORD_OUT, RECORD_LOST };

constexpr int64_t MS = 1000;
constexpr uint32_t WINDOW_START = 32;
constexpr uint32_t WINDOW_MIN = 16;
constexpr uint32_t WINDOW_MAX = 200;
constexpr uint32_t CONTROL_MAX = 512;
// A confirmation waits this long for a packet to travel with, unless this many packets need it.
constexpr int64_t ACK_WAIT = 40 * MS;
constexpr uint32_t ACK_PACKETS = 4;
constexpr uint32_t LOOSE_PER_PACKET = PACKET_MESSAGES - REFS;

void note_loss(Channel& c, bool lost)
{
    const int32_t target = lost ? 65536 : 0;
    c.loss = static_cast<uint32_t>(static_cast<int32_t>(c.loss) + (target - static_cast<int32_t>(c.loss)) / 64);
    if (!lost && c.loss < 64)
        c.loss = 0;
}

void release(Channel& c, TxStream& s)
{
    while (s.base != s.next && s.ring[s.base % WINDOW].state == SLOT_DONE) {
        s.ring[s.base % WINDOW].state = SLOT_FREE;
        s.stuck = 0;
        ++s.base;
        while (s.head && static_cast<int32_t>(s.base - s.head->last) > 0) {
            Block* done = s.head;
            c.queued -= done->size;
            s.head = done->next;
            if (!s.head)
                s.tail = nullptr;
            free(done);
        }
    }
}

void confirm(Channel& c, Record& r)
{
    if (r.state == RECORD_OUT) {
        note_loss(c, false);
        if (r.refs) {
            --c.in_flight;
            if (c.window < c.threshold) {
                ++c.window;
            } else if (++c.growth >= c.window) {
                c.growth = 0;
                ++c.window;
            }
            if (c.window > WINDOW_MAX)
                c.window = WINDOW_MAX;
        }
    }
    for (uint32_t i = 0; i < r.refs; ++i) {
        TxStream& s = c.tx[r.stream[i]];
        if (r.segment[i] - s.base >= s.next - s.base)
            continue;
        Slot& slot = s.ring[r.segment[i] % WINDOW];
        if (slot.state == SLOT_LOST)
            --s.lost;
        slot.state = SLOT_DONE;
        release(c, s);
    }
    r.state = RECORD_FREE;
}

void lose(Channel& c, Record& r)
{
    note_loss(c, true);
    r.state = RECORD_LOST;
    if (!r.refs)
        return;
    --c.in_flight;
    if (r.number > c.recovery) {
        c.window = c.window * 7 / 10;
        if (c.window < WINDOW_MIN)
            c.window = WINDOW_MIN;
        c.threshold = c.window;
        c.recovery = c.number - 1;
    }
    for (uint32_t i = 0; i < r.refs; ++i) {
        TxStream& s = c.tx[r.stream[i]];
        if (r.segment[i] - s.base >= s.next - s.base)
            continue;
        Slot& slot = s.ring[r.segment[i] % WINDOW];
        if (slot.state == SLOT_OUT) {
            slot.state = SLOT_LOST;
            ++s.lost;
        }
    }
}

bool read_ack(Channel& c, const uint8_t* at, int64_t now)
{
    const uint64_t top = get<uint64_t>(at);
    if (top >= c.number)
        return false;
    Record& newest = c.records[top % RECORDS];
    if (top > c.confirmed && newest.state == RECORD_OUT && newest.number == top) {
        int64_t sample = now - newest.sent - get<uint16_t>(at + 8) * 100;
        if (sample < 0)
            sample = 0;
        if (!c.round_trip) {
            c.round_trip = sample;
            c.variation = sample / 2;
        } else {
            const int64_t off = sample > c.round_trip ? sample - c.round_trip : c.round_trip - sample;
            c.variation += (off - c.variation) / 4;
            c.round_trip += (sample - c.round_trip) / 8;
        }
    }
    if (top > c.confirmed) {
        c.confirmed = top;
        c.backoff = 0;
    }
    for (uint32_t word = 0; word < 4; ++word) {
        uint64_t bits = get<uint64_t>(at + 10 + word * 8);
        while (bits) {
            const uint32_t bit = static_cast<uint32_t>(__builtin_ctzll(bits));
            bits &= bits - 1;
            const uint64_t back = word * 64 + bit;
            if (back > top)
                break;
            Record& r = c.records[(top - back) % RECORDS];
            if (r.number == top - back && r.state != RECORD_FREE)
                confirm(c, r);
        }
    }
    return true;
}

void ready(Channel& c, Node* node)
{
    node->next = nullptr;
    if (c.ready_tail)
        c.ready_tail->next = node;
    else
        c.ready_head = node;
    c.ready_tail = node;
}

bool take_segment(Channel& c, uint32_t stream, const uint8_t* at, uint32_t len)
{
    RxStream& s = c.rx[stream];
    if (!s.message) {
        if (len < 4)
            return false;
        const uint32_t total = get<uint32_t>(at);
        if (total > (stream == CONTROL ? CONTROL_MAX : ILN_MESSAGE_MAX))
            return false;
        s.message = node_new(ILN_EV_MESSAGE, total);
        if (!s.message)
            return false;
        s.message->event.stream = stream;
        s.message->event.reliable = 1;
        s.filled = 0;
        c.partial += total;
        at += 4;
        len -= 4;
    }
    if (len > s.message->event.len - s.filled)
        return false;
    memcpy(s.message->bytes() + s.filled, at, len);
    s.filled += len;
    if (s.filled == s.message->event.len) {
        c.partial -= s.filled;
        ready(c, s.message);
        s.message = nullptr;
    }
    return true;
}

bool read_reliable(Channel& c, uint32_t stream, uint32_t number, const uint8_t* at, uint32_t len)
{
    RxStream& s = c.rx[stream];
    const uint32_t ahead = number - s.next;
    if (ahead >= 0x80000000u)
        return true;
    if (ahead >= WINDOW)
        return false;
    if (ahead) {
        Segment*& early = s.early[number % WINDOW];
        if (early)
            return true;
        early = static_cast<Segment*>(malloc(sizeof(Segment) + len));
        if (!early)
            return false;
        early->len = len;
        memcpy(early->bytes(), at, len);
        return true;
    }
    if (!take_segment(c, stream, at, len))
        return false;
    ++s.next;
    while (Segment* early = s.early[s.next % WINDOW]) {
        s.early[s.next % WINDOW] = nullptr;
        const bool ok = take_segment(c, stream, early->bytes(), early->len);
        free(early);
        if (!ok)
            return false;
        ++s.next;
    }
    return true;
}

bool read_loose(Channel& c, uint32_t stream, uint32_t order, const uint8_t* at, uint32_t len)
{
    RxStream& s = c.rx[stream];
    if (static_cast<int32_t>(order - s.order) <= 0)
        return true;
    s.order = order;
    Node* node = node_new(ILN_EV_MESSAGE, len);
    if (!node)
        return true;
    node->event.stream = stream;
    memcpy(node->bytes(), at, len);
    ready(c, node);
    return true;
}

// Length of the frame at the start of these bytes, 0 when the layout is broken.
uint32_t frame_size(const uint8_t* at, uint32_t left)
{
    if (*at == PING)
        return 1;
    if (*at == ACK)
        return left < ACK_SIZE ? 0 : ACK_SIZE;
    if ((*at != UNRELIABLE && *at != RELIABLE) || left < DATA_HEAD)
        return 0;
    const uint32_t size = get<uint16_t>(at + 6);
    return size > SEGMENT || size > left - DATA_HEAD ? 0 : DATA_HEAD + size;
}

bool sendable(const TxStream& s)
{
    return s.lost || (s.next != s.end && s.next - s.base < WINDOW);
}

// The slot of the next segment to send, lost ones first.
Slot* pick(TxStream& s, uint32_t& number)
{
    if (s.lost) {
        for (number = s.base; number != s.next; ++number)
            if (s.ring[number % WINDOW].state == SLOT_LOST)
                return &s.ring[number % WINDOW];
        s.lost = 0;
    }
    if (s.next == s.end || s.next - s.base >= WINDOW)
        return nullptr;
    number = s.next;
    Slot& slot = s.ring[number % WINDOW];
    if (!s.cursor) {
        s.cursor = s.head;
        while (s.cursor && static_cast<int32_t>(number - s.cursor->last) > 0)
            s.cursor = s.cursor->next;
        if (!s.cursor)
            return nullptr;
        s.cursor_at = 0;
    }
    const uint32_t left = s.cursor->size - s.cursor_at;
    slot.block = s.cursor;
    slot.at = s.cursor_at;
    slot.len = static_cast<uint16_t>(left < SEGMENT ? left : SEGMENT);
    slot.state = SLOT_FREE;
    return &slot;
}

void took(TxStream& s, Slot& slot)
{
    if (slot.state == SLOT_LOST) {
        --s.lost;
    } else {
        ++s.next;
        s.cursor_at += slot.len;
        if (s.cursor_at == s.cursor->size) {
            s.cursor = s.cursor->next;
            s.cursor_at = 0;
        }
    }
    slot.state = SLOT_OUT;
}

}  // namespace

Node* node_new(uint32_t kind, uint32_t len)
{
    Node* node = static_cast<Node*>(malloc(sizeof(Node) + len));
    if (!node)
        return nullptr;
    memset(node, 0, sizeof *node);
    node->event.kind = kind;
    node->event.len = len;
    node->event.data = len ? node->bytes() : nullptr;
    return node;
}

void channel_start(Channel& c)
{
    memset(&c, 0, sizeof c);
    c.number = c.oldest = 1;
    c.window = WINDOW_START;
    c.threshold = WINDOW_MAX;
    c.seen[0] = 1;
}

void channel_free(Channel& c)
{
    for (TxStream& s : c.tx) {
        while (Block* block = s.head) {
            s.head = block->next;
            free(block);
        }
    }
    for (RxStream& s : c.rx) {
        free(s.message);
        for (Segment* early : s.early)
            free(early);
    }
    while (Loose* loose = c.loose_head) {
        c.loose_head = loose->next;
        free(loose);
    }
    while (Node* node = c.ready_head) {
        c.ready_head = node->next;
        free(node);
    }
    memset(&c, 0, sizeof c);
}

bool channel_send(Channel& c, uint32_t stream, const void* bytes, uint32_t len)
{
    TxStream& s = c.tx[stream];
    Block* block = static_cast<Block*>(malloc(sizeof(Block) + 4 + len));
    if (!block)
        return false;
    block->next = nullptr;
    block->size = len + 4;
    block->first = s.end;
    s.end += (block->size + SEGMENT - 1) / SEGMENT;
    block->last = s.end - 1;
    put(block->bytes(), len);
    if (len)
        memcpy(block->bytes() + 4, bytes, len);
    if (s.tail)
        s.tail->next = block;
    else
        s.head = block;
    s.tail = block;
    c.queued += block->size;
    return true;
}

bool channel_send_loose(Channel& c, uint32_t stream, const void* bytes, uint32_t len)
{
    Loose* loose = static_cast<Loose*>(malloc(sizeof(Loose) + len));
    if (!loose)
        return false;
    loose->next = nullptr;
    loose->order = ++c.tx[stream].order;
    loose->len = static_cast<uint16_t>(len);
    loose->stream = static_cast<uint8_t>(stream);
    if (len)
        memcpy(loose->bytes(), bytes, len);
    if (c.loose_tail)
        c.loose_tail->next = loose;
    else
        c.loose_head = loose;
    c.loose_tail = loose;
    if (++c.loose > LOOSE_MAX) {
        Loose* oldest = c.loose_head;
        c.loose_head = oldest->next;
        free(oldest);
        --c.loose;
    }
    return true;
}

bool channel_loose_waiting(const Channel& c)
{
    return c.loose_head != nullptr;
}

bool channel_bulk_waiting(const Channel& c)
{
    const TxStream& s = c.tx[ILN_STREAM_BULK];
    return s.next != s.end && s.next - s.base < WINDOW && c.in_flight < c.window;
}

bool channel_fresh(const Channel& c, uint64_t number)
{
    if (number > c.seen_top)
        return true;
    const uint64_t back = c.seen_top - number;
    return back < WINDOW && !(c.seen[back / 64] >> (back % 64) & 1);
}

void channel_seen(Channel& c, uint64_t number, int64_t now)
{
    if (number > c.seen_top) {
        c.seen_at = now;
        const uint64_t step = number - c.seen_top;
        if (step >= WINDOW) {
            memset(c.seen, 0, sizeof c.seen);
        } else {
            const uint32_t words = static_cast<uint32_t>(step / 64), bits = static_cast<uint32_t>(step % 64);
            for (int i = 3; i >= 0; --i) {
                const uint64_t high = i >= static_cast<int>(words) ? c.seen[i - words] : 0;
                const uint64_t low = i > static_cast<int>(words) ? c.seen[i - words - 1] : 0;
                c.seen[i] = bits ? (high << bits | low >> (64 - bits)) : high;
            }
        }
        c.seen_top = number;
        c.seen[0] |= 1;
    } else {
        const uint64_t back = c.seen_top - number;
        c.seen[back / 64] |= 1ull << (back % 64);
    }
}

bool channel_read(Channel& c, const uint8_t* body, uint32_t len, bool allow_user, bool allow_control, int64_t now)
{
    bool answer = false, urgent = false;
    uint32_t messages = 0;
    for (uint32_t at = 0, size = 0; at < len; at += size) {
        const uint8_t* frame = body + at;
        size = frame_size(frame, len - at);
        if (!size)
            return false;
        if (frame[0] == ACK) {
            if (!read_ack(c, frame + 1, now))
                return false;
            continue;
        }
        answer = true;
        if (frame[0] == PING)
            continue;
        const uint32_t stream = frame[1], number = get<uint32_t>(frame + 2), bytes = size - DATA_HEAD;
        const bool control = stream == CONTROL && frame[0] == RELIABLE;
        urgent = urgent || control;
        if (++messages > PACKET_MESSAGES || (control ? !allow_control : stream >= ILN_STREAMS || !allow_user))
            return false;
        if (frame[0] == UNRELIABLE ? !read_loose(c, stream, number, frame + DATA_HEAD, bytes)
                                   : !bytes || !read_reliable(c, stream, number, frame + DATA_HEAD, bytes))
            return false;
    }
    if (answer) {
        if (!c.ack_since)
            c.ack_since = now;
        c.unconfirmed += urgent ? ACK_PACKETS : 1;
    }
    return true;
}

bool channel_read_acks(Channel& c, const uint8_t* body, uint32_t len, int64_t now)
{
    for (uint32_t at = 0, size = 0; at < len; at += size) {
        size = frame_size(body + at, len - at);
        if (!size || (body[at] == ACK && !read_ack(c, body + at + 1, now)))
            return false;
    }
    return true;
}

bool channel_holds_reliable(const uint8_t* body, uint32_t len)
{
    for (uint32_t at = 0, size = 0; at < len; at += size) {
        size = frame_size(body + at, len - at);
        if (!size)
            return false;
        if (body[at] == RELIABLE)
            return true;
    }
    return false;
}

void channel_confirm_now(Channel& c)
{
    if (!c.ack_since)
        c.ack_since = 1;
    c.unconfirmed += ACK_PACKETS;
}

int64_t channel_stuck(const Channel& c)
{
    int64_t longest = 0;
    for (const TxStream& s : c.tx)
        if (s.stuck > longest)
            longest = s.stuck;
    return longest;
}

void channel_tick(Channel& c, bool heard, int64_t now)
{
    if (heard && c.ticked)
        for (TxStream& s : c.tx)
            s.stuck = s.base == s.next ? 0 : s.stuck + now - c.ticked;
    c.ticked = now;
    const int64_t trip = c.round_trip ? c.round_trip : 200 * MS;
    int64_t timeout = trip + 4 * c.variation + 50 * MS;
    if (timeout > 1000 * MS)
        timeout = 1000 * MS;
    timeout <<= c.backoff;
    const int64_t passed = trip + trip / 4 + 10 * MS;
    bool silent = false;
    for (uint64_t number = c.oldest; number < c.number; ++number) {
        Record& r = c.records[number % RECORDS];
        if (r.number == number && r.state == RECORD_OUT) {
            const int64_t age = now - r.sent;
            if (age > timeout || (number < c.confirmed && age > passed)) {
                silent = silent || age > timeout;
                lose(c, r);
            }
        }
        if (number == c.oldest && !(r.number == number && r.state == RECORD_OUT))
            ++c.oldest;
    }
    if (silent && c.backoff < 2)
        ++c.backoff;
}

uint32_t channel_build(Channel& c, uint8_t* body, bool ping, int64_t now, uint64_t& number)
{
    uint32_t at = 0;
    bool answer = false;
    number = c.number;
    Record& r = c.records[number % RECORDS];
    if (r.state == RECORD_OUT)
        lose(c, r);
    r.refs = 0;
    r.state = RECORD_FREE;

    if (c.ack_since) {
        const int64_t wait = (now - c.seen_at) / 100;
        body[at] = ACK;
        put(body + at + 1, c.seen_top);
        put(body + at + 9, static_cast<uint16_t>(wait < 65535 ? wait : 65535));
        memcpy(body + at + 11, c.seen, 32);
        at += ACK_SIZE;
    }
    for (uint32_t i = 0; i < LOOSE_PER_PACKET && c.loose_head; ++i) {
        Loose* loose = c.loose_head;
        if (at + DATA_HEAD + loose->len > BODY_MAX)
            break;
        body[at] = UNRELIABLE;
        body[at + 1] = loose->stream;
        put(body + at + 2, loose->order);
        put(body + at + 6, loose->len);
        memcpy(body + at + DATA_HEAD, loose->bytes(), loose->len);
        at += DATA_HEAD + loose->len;
        answer = true;
        c.loose_head = loose->next;
        if (!c.loose_head)
            c.loose_tail = nullptr;
        --c.loose;
        free(loose);
    }
    if (c.in_flight < c.window) {
        const uint32_t start = c.turn++;
        for (bool more = true; more && r.refs < REFS;) {
            more = false;
            for (uint32_t i = 0; i < STREAMS && r.refs < REFS; ++i) {
                const uint32_t stream = i ? (start + i) % ILN_STREAMS : CONTROL;
                TxStream& s = c.tx[stream];
                if ((stream != CONTROL && !c.user_open) || !sendable(s))
                    continue;
                uint32_t segment = 0;
                Slot* slot = pick(s, segment);
                if (!slot || at + DATA_HEAD + slot->len > BODY_MAX)
                    continue;
                body[at] = RELIABLE;
                body[at + 1] = static_cast<uint8_t>(stream);
                put(body + at + 2, segment);
                put(body + at + 6, slot->len);
                memcpy(body + at + DATA_HEAD, slot->block->bytes() + slot->at, slot->len);
                at += DATA_HEAD + slot->len;
                took(s, *slot);
                r.stream[r.refs] = static_cast<uint8_t>(stream);
                r.segment[r.refs++] = segment;
                answer = more = true;
            }
        }
    }
    if (ping && !answer) {
        body[at++] = PING;
        answer = true;
    }
    if (!at || (!answer && c.unconfirmed < ACK_PACKETS && now - c.ack_since < ACK_WAIT))
        return 0;
    if (answer) {
        r.number = number;
        r.sent = now;
        r.state = RECORD_OUT;
        if (r.refs)
            ++c.in_flight;
    }
    c.ack_since = 0;
    c.unconfirmed = 0;
    ++c.number;
    return at;
}

}  // namespace iln
