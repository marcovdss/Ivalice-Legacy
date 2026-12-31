"""Stands in for the loader's flag service across separate Lua runtimes: one owner per flag, watchers per runtime."""


class FlagBus:
    PREFIX = ('IvaliceLegacy.resist.', 'IvaliceLegacy.foes.')

    def __init__(self):
        self.flags = {}
        self.watchers = {}
        self.registrations = {}

    def attach(self, lua, owner):
        event = lua.globals().event
        original = {k: event[k] for k in ('createFlag', 'setFlag', 'getFlag', 'registerFlagCallback')}

        def mine(name):
            return isinstance(name, str) and name.startswith(self.PREFIX)

        def create(name, value=None):
            if not mine(name):
                return original['createFlag'](name, value) if original['createFlag'] else False
            if name in self.flags:
                return self.flags[name][0] == owner
            self.flags[name] = (owner, value)
            for cb in list(self.watchers.get(name, [])):
                cb(1, value)
            return True

        def set_(name, value):
            if not mine(name):
                return original['setFlag'](name, value) if original['setFlag'] else False
            held = self.flags.get(name)
            if held is None or held[0] != owner:
                return False
            changed = held[1] != value
            self.flags[name] = (owner, value)
            if changed:
                for cb in list(self.watchers.get(name, [])):
                    cb(4, value)
            return True

        def get(name):
            if not mine(name):
                return original['getFlag'](name) if original['getFlag'] else None
            held = self.flags.get(name)
            return held[1] if held else None

        def watch(name, cb, duration=None):
            if not mine(name):
                return original['registerFlagCallback'](name, cb) if original['registerFlagCallback'] else False
            self.registrations[name] = self.registrations.get(name, 0) + 1     # a persisting registration, flag or not
            self.watchers.setdefault(name, []).append(cb)
            if name in self.flags:
                cb(1, self.flags[name][1])
            return True

        event['createFlag'], event['setFlag'], event['getFlag'], event['registerFlagCallback'] = create, set_, get, watch
