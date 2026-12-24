"""Debugger for Java programs: speaks the Java Debug Wire Protocol with the JVM on the brick."""

import re
import struct
import threading

SINGLE_STEP, BREAKPOINT, EXCEPTION, CLASS_PREPARE, VM_START, VM_DEATH = 1, 2, 4, 8, 90, 99
ALL = 2  # suspend all threads
LIBRARIES = ("java.*", "javax.*", "sun.*", "com.sun.*", "jdk.*", "dev.bricked.*")
PRIMITIVE = {"B": ">b", "C": ">H", "D": ">d", "F": ">f", "I": ">i", "J": ">q", "S": ">h", "Z": ">?"}
NAMES = {"B": "byte", "C": "char", "D": "double", "F": "float", "I": "int", "J": "long", "S": "short", "Z": "boolean", "V": "void"}
BOXES = {f"Ljava/lang/{n};" for n in ("Integer", "Long", "Short", "Byte", "Character", "Boolean", "Double", "Float")}
MAX_TEXT = 1000


class JavaError(Exception):
    pass


def type_name(signature):
    if signature.startswith("["):
        return type_name(signature[1:]) + "[]"
    if signature.startswith("L"):
        return signature[1:-1].replace("/", ".")
    return NAMES.get(signature, signature)


def arguments_of(signature):
    return re.findall(r"\[*(?:L[^;]+;|[BCDFIJSZ])", signature[1 : signature.index(")")])


class Value:
    """tag is the first letter of the type: a primitive one, L for objects, [ for arrays, s for strings"""

    def __init__(self, tag, value):
        self.tag, self.value = tag, value

    @property
    def is_object(self):
        return self.tag not in PRIMITIVE and self.tag != "V"

    @property
    def is_null(self):
        return self.is_object and self.value == 0


class Reader:
    def __init__(self, data, sizes):
        self.data, self.at, self.sizes = data, 0, sizes

    def take(self, form):
        value = struct.unpack_from(form, self.data, self.at)[0]
        self.at += struct.calcsize(form)
        return value

    def u1(self):
        return self.take(">B")

    def i4(self):
        return self.take(">i")

    def i8(self):
        return self.take(">q")

    def text(self):
        n = self.i4()
        self.at += n
        return self.data[self.at - n : self.at].decode("utf-8", "surrogatepass")

    def number(self, what):
        n = self.sizes[what]
        self.at += n
        return int.from_bytes(self.data[self.at - n : self.at], "big")

    def location(self):
        return self.u1(), self.number("type"), self.number("method"), self.i8()

    def value(self, tag=None):
        tag = tag or chr(self.u1())
        if tag == "V":
            return Value(tag, None)
        return Value(tag, self.take(PRIMITIVE[tag]) if tag in PRIMITIVE else self.number("object"))


class Method:
    def __init__(self, number, name, signature, flags):
        self.number, self.name, self.signature, self.static = number, name, signature, bool(flags & 8)
        self.abstract_or_native = bool(flags & 0x500)


class Class:
    def __init__(self, number, signature):
        self.number, self.signature = number, signature
        self.methods = self.fields = self.parents = self.source = None


class Java:
    """connect() gives a new connection to the JVM. event(kind, thread, ...) is called on a thread of its own."""

    def __init__(self, stream, event):
        self.stream, self.on_event = stream, event
        self.sizes = {"field": 8, "method": 8, "object": 8, "type": 8, "frame": 8}
        self.answers, self.next, self.closed = {}, 0, False
        self.lock = threading.Condition()
        self.classes = {}  # number -> Class
        self.lines = {}
        self.stream.send(b"JDWP-Handshake")
        self.buffer = b""
        self.data = iter(stream)
        if self.exactly(14) != b"JDWP-Handshake":
            raise JavaError("this is not a JVM")
        threading.Thread(target=self.read, daemon=True).start()
        r = self.ask(1, 7)
        for what in ("field", "method", "object", "type", "frame"):
            self.sizes[what] = r.i4()

    # ---------------------------------------------------------------- packets

    def exactly(self, n):
        while len(self.buffer) < n:
            self.buffer += next(self.data)
        out, self.buffer = self.buffer[:n], self.buffer[n:]
        return out

    def read(self):
        try:
            while True:
                size, number, flags, code = struct.unpack(">IIBH", self.exactly(11))
                data = self.exactly(size - 11)
                if flags & 0x80:
                    with self.lock:
                        self.answers[number] = (code, data)
                        self.lock.notify_all()
                elif code == 64 << 8 | 100:
                    threading.Thread(target=self.composite, args=(data,), daemon=True).start()
        except Exception:  # noqa: BLE001 - the JVM has ended
            pass
        with self.lock:
            self.closed = True
            self.lock.notify_all()

    def ask(self, group, command, data=b""):
        with self.lock:
            self.next += 1
            number = self.next
            self.stream.send(struct.pack(">IIBBB", len(data) + 11, number, 0, group, command) + data)
            self.lock.wait_for(lambda: number in self.answers or self.closed, 30)
            if number not in self.answers:
                raise JavaError("the program has ended" if self.closed else "the JVM does not answer")
            code, data = self.answers.pop(number)
        if code:
            raise JavaError({10: "the thread has ended", 13: "the thread runs", 20: "the object does not exist any more", 35: "this value has another type",
                             101: "there are no names of variables, the class was compiled without -g", 112: "the program has ended"}.get(code, f"error {code} of the JVM"))
        return Reader(data, self.sizes)

    def n(self, what, value):
        return value.to_bytes(self.sizes[what], "big")

    @staticmethod
    def s(text):
        data = text.encode()
        return struct.pack(">I", len(data)) + data

    def v(self, value, tagged=True):
        data = struct.pack(PRIMITIVE[value.tag], value.value) if value.tag in PRIMITIVE else self.n("object", value.value)
        return (value.tag.encode() if tagged else b"") + data

    def composite(self, data):
        r = Reader(data, self.sizes)
        policy = r.u1()
        events = []
        for _ in range(r.i4()):
            kind, request = r.u1(), r.i4()
            if kind in (BREAKPOINT, SINGLE_STEP):
                events.append((kind, request, r.number("object"), r.location()))
            elif kind == EXCEPTION:
                events.append((kind, request, r.number("object"), r.location(), r.value(), r.location()))
            elif kind == CLASS_PREPARE:
                thread, _, number, signature, _ = r.number("object"), r.u1(), r.number("type"), r.text(), r.i4()
                events.append((kind, request, thread, self.class_of(number, signature)))
            elif kind == VM_START:
                events.append((kind, request, r.number("object")))
            elif kind == VM_DEATH:
                events.append((kind, request, 0))
            else:
                break
        self.on_event(events, policy)

    # ---------------------------------------------------------------- requests of events

    def request(self, kind, policy, *modifiers):
        return self.ask(15, 1, bytes([kind, policy]) + struct.pack(">I", len(modifiers)) + b"".join(modifiers)).i4()

    def clear(self, kind, request):
        self.ask(15, 2, bytes([kind]) + struct.pack(">i", request))

    def on_classes(self):
        return self.request(CLASS_PREPARE, ALL, *(b"\x06" + self.s(p) for p in LIBRARIES))

    def breakpoint(self, location):
        return self.request(BREAKPOINT, ALL, b"\x07" + self.at(location))

    def step(self, thread, depth):
        filters = [b"\x06" + self.s(p) for p in LIBRARIES]
        return self.request(SINGLE_STEP, ALL, b"\x0a" + self.n("object", thread) + struct.pack(">ii", 1, depth), *filters, b"\x01" + struct.pack(">i", 1))

    def exceptions(self, caught, uncaught):
        return self.request(EXCEPTION, ALL, b"\x08" + self.n("type", 0) + bytes([caught, uncaught]), *([] if uncaught and not caught else [b"\x06" + self.s(p) for p in LIBRARIES]))

    def at(self, location):
        tag, c, m, index = location
        return bytes([tag]) + self.n("type", c) + self.n("method", m) + struct.pack(">q", index)

    def suspend(self):
        self.ask(1, 8)

    def resume(self):
        self.ask(1, 9)

    # ---------------------------------------------------------------- classes

    def class_of(self, number, signature=None):
        if number not in self.classes:
            self.classes[number] = Class(number, signature or self.ask(2, 1, self.n("type", number)).text())
        return self.classes[number]

    def source_of(self, c):
        """package/File.java"""
        if c.source is None:
            try:
                name = self.ask(2, 7, self.n("type", c.number)).text()
            except JavaError:
                name = "?"
            c.source = c.signature[1:-1].rpartition("/")[0] + "/" + name if "/" in c.signature else name
        return c.source

    def methods_of(self, c):
        if c.methods is None:
            r = self.ask(2, 5, self.n("type", c.number))
            c.methods = [Method(r.number("method"), r.text(), r.text(), r.i4()) for _ in range(r.i4())]
        return c.methods

    def fields_of(self, c):
        if c.fields is None:
            r = self.ask(2, 4, self.n("type", c.number))
            c.fields = [(r.number("field"), r.text(), r.text(), r.i4()) for _ in range(r.i4())]
        return c.fields

    def line_table(self, c, method):
        key = c.number, method
        if key not in self.lines:
            table = []
            try:
                r = self.ask(6, 1, self.n("type", c.number) + self.n("method", method))
                r.i8(), r.i8()
                table = [(r.i8(), r.i4()) for _ in range(r.i4())]
            except JavaError:  # native methods have none
                pass
            self.lines[key] = table
        return self.lines[key]

    def line_of(self, location):
        _, c, m, index = location
        line = 0
        for start, number in self.line_table(self.class_of(c), m):
            if start <= index:
                line = number
        return line

    def locations(self, c, line):
        """The first line with code from this one on: (line, [locations])"""
        best = {}
        for m in self.methods_of(c):
            table = self.line_table(c, m.number)
            if not table or not min(n for _, n in table) <= line <= max(n for _, n in table):
                continue
            wanted = min(n for _, n in table if n >= line)
            best.setdefault(wanted, []).append((1, c.number, m.number, min(i for i, n in table if n == wanted)))
        return min(best.items()) if best else (0, [])

    def family(self, c):
        """The class and all that it extends"""
        while c:
            yield c
            try:
                parent = self.ask(3, 1, self.n("type", c.number)).number("type")
            except JavaError:
                return
            c = self.class_of(parent) if parent else None

    # ---------------------------------------------------------------- threads and frames

    def threads(self):
        r = self.ask(1, 4)
        out = []
        for number in [r.number("object") for _ in range(r.i4())]:
            try:
                out.append((number, self.ask(11, 1, self.n("object", number)).text()))
            except JavaError:
                pass
        return out

    def frames(self, thread):
        r = self.ask(11, 6, self.n("object", thread) + struct.pack(">ii", 0, -1))
        return [(r.number("frame"), r.location()) for _ in range(r.i4())]

    def frame_name(self, location):
        c = self.class_of(location[1])
        m = next((m.name for m in self.methods_of(c) if m.number == location[2]), "?")
        return f"{type_name(c.signature)}.{m}"

    def variables(self, thread, frame, location):
        """[(name, signature, slot, Value)]"""
        _, c, m, index = location
        try:
            r = self.ask(6, 2, self.n("type", c) + self.n("method", m))
        except JavaError:
            return []
        r.i4()
        found = []
        for _ in range(r.i4()):
            start, name, signature, size, slot = r.i8(), r.text(), r.text(), r.i4(), r.i4()
            if start <= index < start + size and name != "this":
                found.append((name, signature, slot))
        if not found:
            return []
        r = self.ask(16, 1, self.n("object", thread) + self.n("frame", frame) + struct.pack(">i", len(found))
                     + b"".join(struct.pack(">i", slot) + s[:1].encode() for _, s, slot in found))
        r.i4()
        return [(*f, r.value()) for f in found]

    def this(self, thread, frame):
        value = self.ask(16, 3, self.n("object", thread) + self.n("frame", frame)).value()
        return None if value.is_null else value

    def set_variable(self, thread, frame, slot, value):
        self.ask(16, 2, self.n("object", thread) + self.n("frame", frame) + struct.pack(">ii", 1, slot) + self.v(value))

    # ---------------------------------------------------------------- objects

    def class_of_object(self, value):
        r = self.ask(9, 1, self.n("object", value.value))
        r.u1()
        return self.class_of(r.number("type"))

    def static_fields(self, c):
        fields = [f for f in self.fields_of(c) if f[3] & 8]
        if not fields:
            return []
        r = self.ask(2, 6, self.n("type", c.number) + struct.pack(">i", len(fields)) + b"".join(self.n("field", f[0]) for f in fields))
        r.i4()
        return [(f, r.value()) for f in fields]

    def object_fields(self, value):
        out = []
        for c in self.family(self.class_of_object(value)):
            fields = [f for f in self.fields_of(c) if not f[3] & 8]
            if fields:
                r = self.ask(9, 2, self.n("object", value.value) + struct.pack(">i", len(fields)) + b"".join(self.n("field", f[0]) for f in fields))
                r.i4()
                out += [(f, r.value()) for f in fields]
        return out

    def set_field(self, value, field, new):
        self.ask(9, 3, self.n("object", value.value) + struct.pack(">i", 1) + self.n("field", field[0]) + self.v(new, False))

    def set_static(self, c, field, new):
        self.ask(3, 2, self.n("type", c.number) + struct.pack(">i", 1) + self.n("field", field[0]) + self.v(new, False))

    def array_length(self, value):
        return self.ask(13, 1, self.n("object", value.value)).i4()

    def array(self, value, first, count):
        count = max(0, min(count, self.array_length(value) - first))
        if not count:
            return []
        r = self.ask(13, 2, self.n("object", value.value) + struct.pack(">ii", first, count))
        tag = chr(r.u1())
        return [r.value(tag if tag in PRIMITIVE else None) for _ in range(r.i4())]

    def set_element(self, value, index, new):
        self.ask(13, 3, self.n("object", value.value) + struct.pack(">ii", index, 1) + self.v(new, False))

    def string(self, value):
        return self.ask(10, 1, self.n("object", value.value)).text()

    def new_string(self, text):
        return Value("s", self.ask(1, 11, self.s(text)).number("object"))

    def call(self, thread, target, c, method, arguments):
        """target is None for a static method. The breakpoints do not work meanwhile."""
        tail = struct.pack(">i", len(arguments)) + b"".join(self.v(a) for a in arguments) + struct.pack(">i", 1)
        where = self.n("object", thread) + (self.n("type", c.number) if target else b"") + self.n("method", method.number)
        r = self.ask(9, 6, self.n("object", target.value) + where + tail) if target else self.ask(3, 3, self.n("type", c.number) + where + tail)
        result, error = r.value(), r.value()
        if not error.is_null:
            raise JavaError(type_name(self.class_of_object(error).signature))
        return result

    def find_method(self, c, name, arguments, static=None):
        """The best one for these values"""
        best = None
        for k in self.family(c):
            for m in self.methods_of(k):
                if m.name != name or (static and not m.static):
                    continue
                wanted = arguments_of(m.signature)
                if len(wanted) != len(arguments):
                    continue
                points, converted = 0, []
                for s, a in zip(wanted, arguments):
                    if a.is_object != (s[0] in "L["):
                        break
                    if not a.is_object:
                        try:
                            new = convert(a, s)
                        except JavaError:
                            break
                        points += (s == a.tag) * 2 + (s in "JD")
                        a = new
                    elif a.tag == "s":
                        if s not in ("Ljava/lang/String;", "Ljava/lang/Object;", "Ljava/lang/CharSequence;"):
                            break
                        points += s == "Ljava/lang/String;"
                    converted.append(a)
                else:
                    if best is None or points > best[0]:
                        best = points, k, m, converted
            if best:
                return best[1:]
        raise JavaError(f"there is no method {name} for these arguments")

    def invoke(self, thread, target, name, *arguments):
        c, m, converted = self.find_method(self.class_of_object(target), name, arguments)
        return self.call(thread, None if m.static else target, c, m, converted)

    # ---------------------------------------------------------------- text of values

    def show(self, value):
        """(text, type, does it have parts)"""
        if value.tag == "V":
            return "void", "void", False
        if not value.is_object:
            return literal(value), NAMES[value.tag], False
        if value.is_null:
            return "null", "null", False
        if value.tag == "s":
            text = self.string(value)
            return '"' + (text[:MAX_TEXT] + "…" if len(text) > MAX_TEXT else text) + '"', "String", False
        c = self.class_of_object(value)
        name = type_name(c.signature)
        short = name.rpartition(".")[2]
        if value.tag == "[":
            n = self.array_length(value)
            element = c.signature[1:]
            text = short.replace("[]", f"[{n}]", 1)
            if element in PRIMITIVE:
                text += " {" + ", ".join(literal(v) for v in self.array(value, 0, 10)) + (", …" if n > 10 else "") + "}"
            return text, name, n > 0
        if c.signature in BOXES:
            return literal(self.object_fields(value)[0][1]), name, False
        fields = self.object_fields(value)
        for f, v in fields:
            if f[1] == "name" and any(k.signature == "Ljava/lang/Enum;" for k in self.family(c)) and v.tag == "s":
                return self.string(v), name, True
            if f[1] == "size" and v.tag == "I" and name.startswith("java.util."):
                return f"{short} size = {v.value}", name, v.value > 0
        return f"{short}@{value.value:x}", name, bool(fields)

    def children(self, value, thread, first=0, count=100):
        """[(name, Value)]"""
        if value.tag == "[":
            return [(f"[{i}]", v) for i, v in enumerate(self.array(value, first, count), first)]
        name = type_name(self.class_of_object(value).signature)
        if name.startswith("java.util.") and thread:
            try:
                try:
                    elements = self.array(self.invoke(thread, value, "toArray"), first, count)
                    return [(f"[{i}]", v) for i, v in enumerate(elements, first)]
                except JavaError:
                    entries = self.array(self.invoke(thread, self.invoke(thread, value, "entrySet"), "toArray"), first, count)
                    return [(self.show(self.invoke(thread, e, "getKey"))[0], self.invoke(thread, e, "getValue")) for e in entries]
            except JavaError:
                pass
        return [(f[1], v) for f, v in self.object_fields(value)[first : first + count]]


def literal(value):
    if value.tag == "Z":
        return "true" if value.value else "false"
    if value.tag == "C":
        return f"'{chr(value.value)}'" if value.value >= 32 else f"'\\u{value.value:04x}'"
    if value.tag == "F":
        return f"{value.value:.7g}"
    return str(value.value)


def convert(value, signature):
    """A primitive value as another type"""
    tag = signature[0]
    if value.tag == tag:
        return value
    if tag not in PRIMITIVE or value.tag not in PRIMITIVE or "Z" in (tag, value.tag):
        raise JavaError("this value has another type")
    if tag in "FD":
        return Value(tag, float(value.value))
    if value.tag in "FD":
        raise JavaError("this value has another type")
    try:
        struct.pack(PRIMITIVE[tag], value.value)
    except struct.error:
        raise JavaError("the number is too big for this type") from None
    return Value(tag, value.value)


# ---------------------------------------------------------------- expressions

TOKEN = re.compile(r"""\s*(?:(?P<number>0[xX][0-9a-fA-F]+[lL]?|(?:\d+\.\d*|\.\d+|\d+)(?:[eE][+-]?\d+)?[fFdDlL]?)|(?P<name>[^\W\d][\w$]*)
    |(?P<string>"(?:\\.|[^"\\])*")|(?P<char>'(?:\\.|[^'\\])+')|(?P<sign>&&|\|\||==|!=|<=|>=|<<|>>>|>>|[-+*/%<>!~&|^().,\[\]?:=]))""", re.X)
LEVELS = [["||"], ["&&"], ["|"], ["^"], ["&"], ["==", "!="], ["<", ">", "<=", ">="], ["<<", ">>", ">>>"], ["+", "-"], ["*", "/", "%"]]
RANK = "BSCIJFD"


class Expression:
    """The part of Java that is useful in a debugger: variables, fields, arrays, calls of methods and operators"""

    @property
    def frame(self):
        """Every call of a method makes the old numbers of the frames invalid."""
        return self.java.frames(self.thread)[self.depth][0]

    def __init__(self, java, text, thread, frame, location):
        self.java, self.thread, self.location = java, thread, location
        self.depth = [number for number, _ in java.frames(thread)].index(frame)
        self.tokens, at = [], 0
        text = text.strip().rstrip(";").rstrip()
        while at < len(text):
            m = TOKEN.match(text, at)
            if not m:
                raise JavaError(f"wrong expression: {text[at:].strip()}")
            self.tokens.append((m.lastgroup, m[m.lastgroup]))
            at = m.end()
        self.at = 0
        self.store = None  # how to change the last value
        self.dry = 0  # inside of the part of && || ?: that must not be done

    def peek(self):
        return self.tokens[self.at][1] if self.at < len(self.tokens) else None

    def accept(self, *signs):
        if self.at < len(self.tokens) and self.tokens[self.at][0] == "sign" and self.tokens[self.at][1] in signs:
            self.at += 1
            return self.tokens[self.at - 1][1]
        return None

    def expect(self, sign):
        if not self.accept(sign):
            raise JavaError(f"{sign} is missing")

    def run(self):
        value = self.assignment()
        if self.at != len(self.tokens):
            raise JavaError(f"wrong expression at {self.peek()}")
        if isinstance(value, Class):
            raise JavaError(f"{type_name(value.signature)} is a class")
        return value

    def assignment(self):
        value = self.choice()
        if self.accept("="):
            if not self.store:
                raise JavaError("this cannot be changed")
            store = self.store
            value = self.assignment()
            store(value)
        return value

    def choice(self):
        value = self.binary(0)
        if self.accept("?"):
            yes = self.dry or self.truth(value)
            self.dry += not yes
            a = self.choice()
            self.dry -= not yes
            self.expect(":")
            self.dry += bool(yes)
            b = self.choice()
            self.dry -= bool(yes)
            return a if yes else b
        return value

    def truth(self, value):
        value = self.unbox(value)
        if value.tag != "Z":
            raise JavaError("this is not a boolean")
        return value.value

    def binary(self, level):
        if level == len(LEVELS):
            return self.unary()
        left = self.binary(level + 1)
        while sign := self.accept(*LEVELS[level]):
            self.store = None
            if sign in ("&&", "||"):
                known = not self.dry and self.truth(left) == (sign == "||")
                self.dry += known
                right = self.binary(level + 1)
                self.dry -= known
                if not self.dry and not known:
                    left = Value("Z", self.truth(right))
                continue
            right = self.binary(level + 1)
            if not self.dry:
                left = self.compute(sign, left, right)
        return left

    def text(self, value):
        if value.tag == "s" and not value.is_null:
            return self.java.string(value)
        if value.tag == "C":
            return chr(value.value)
        if value.is_object and not value.is_null:
            return self.java.string(self.java.invoke(self.thread, value, "toString"))
        return "null" if value.is_object else literal(value)

    def unbox(self, value):
        if isinstance(value, Class):
            raise JavaError(f"{type_name(value.signature)} is a class")
        if value.tag == "L" and not value.is_null and self.java.class_of_object(value).signature in BOXES:
            return self.java.object_fields(value)[0][1]
        return value

    def compute(self, sign, a, b):
        if sign == "+" and "s" in (a.tag, b.tag):
            return self.java.new_string(self.text(a) + self.text(b))
        if sign in ("==", "!=") and a.is_object and b.is_object:
            return Value("Z", (a.value == b.value) == (sign == "=="))
        a, b = self.unbox(a), self.unbox(b)
        if a.tag == b.tag == "Z":
            result = {"==": a.value == b.value, "!=": a.value != b.value, "&": a.value & b.value, "|": a.value | b.value, "^": a.value ^ b.value}.get(sign)
            if result is not None:
                return Value("Z", bool(result))
        if a.tag not in RANK or b.tag not in RANK:
            raise JavaError(f"{sign} does not work with these values")
        x, y = a.value, b.value
        if sign in ("==", "!=", "<", ">", "<=", ">="):
            return Value("Z", {"==": x == y, "!=": x != y, "<": x < y, ">": x > y, "<=": x <= y, ">=": x >= y}[sign])
        tag = max("I", a.tag, b.tag, key=RANK.index)
        real = tag in "FD"
        if sign in ("/", "%") and y == 0:
            if not real:
                raise JavaError("java.lang.ArithmeticException: / by zero")
            return Value(tag, float("nan") if sign == "%" or x == 0 else float("inf") if x > 0 else float("-inf"))
        bits = 64 if tag == "J" else 32
        if sign in ("&", "|", "^", "<<", ">>", ">>>"):
            if real:
                raise JavaError(f"{sign} does not work with these values")
            y = y & bits - 1 if sign in ("<<", ">>", ">>>") else y
            x = {"&": int.__and__, "|": int.__or__, "^": int.__xor__, "<<": int.__lshift__, ">>": int.__rshift__,
                 ">>>": lambda x, y: (x & (1 << bits) - 1) >> y}[sign](x, y)
        elif sign in ("/", "%"):
            q = x / y if real else abs(x) // abs(y) * (1 if (x < 0) == (y < 0) else -1)
            x = q if sign == "/" else x - y * (int(q) if real else q)
        else:
            x = {"+": x + y, "-": x - y, "*": x * y}[sign]
        return Value(tag, float(x)) if real else self.fit(tag, x)

    @staticmethod
    def fit(tag, x):
        bits = 64 if tag == "J" else 32
        return Value(tag, (x + (1 << bits - 1)) % (1 << bits) - (1 << bits - 1))

    def unary(self):
        sign = self.accept("-", "+", "!", "~")
        if not sign:
            return self.postfix()
        value = self.unbox(self.unary())
        self.store = None
        if self.dry:
            return value
        if sign == "!":
            return Value("Z", not self.truth(value))
        if value.tag not in RANK or (sign == "~" and value.tag in "FD"):
            raise JavaError(f"{sign} does not work with this value")
        tag = max("I", value.tag, key=RANK.index)
        x = {"-": -value.value, "+": value.value, "~": ~value.value if sign == "~" else 0}[sign]
        return Value(tag, x) if tag in "FD" else self.fit(tag, x)

    def arguments(self):
        out = []
        if self.accept(")"):
            return out
        while True:
            out.append(self.choice())
            if self.accept(")"):
                return out
            self.expect(",")

    def postfix(self):
        value = self.first()
        while True:
            if self.accept("."):
                kind, name = self.tokens[self.at] if self.at < len(self.tokens) else ("", "")
                if kind != "name":
                    raise JavaError("a name is missing after the dot")
                self.at += 1
                if self.accept("("):
                    arguments = self.arguments()
                    self.store = None
                    if not self.dry:
                        value = self.method(value, name, arguments)
                elif not self.dry:
                    value = self.field(value, name)
            elif self.accept("["):
                index = self.choice()
                self.expect("]")
                if not self.dry:
                    value = self.element(value, self.unbox(index))
            else:
                return value

    def method(self, value, name, arguments):
        if isinstance(value, Class):
            c, m, converted = self.java.find_method(value, name, arguments, static=True)
            return self.java.call(self.thread, None, c, m, converted)
        if not value.is_object or value.is_null:
            raise JavaError("java.lang.NullPointerException" if value.is_object else f"{NAMES[value.tag]} has no methods")
        return self.java.invoke(self.thread, value, name, *arguments)

    def static(self, c, name):
        for k in self.java.family(c):
            for f, v in self.java.static_fields(k):
                if f[1] == name:
                    self.store = lambda new, k=k, f=f: self.java.set_static(k, f, self.fitting(new, f[2]))
                    return v
        return None

    def field(self, value, name):
        if isinstance(value, Class):
            found = self.static(value, name)
            if found is None:
                found = self.java_class(f"{type_name(value.signature)}${name}")
            if found is None:
                raise JavaError(f"{type_name(value.signature)} has no field {name}")
            return found
        if isinstance(value, str):  # a part of the name of a package
            return self.java_class(f"{value}.{name}") or f"{value}.{name}"
        if value.is_null:
            raise JavaError("java.lang.NullPointerException")
        if value.tag == "[" and name == "length":
            self.store = None
            return Value("I", self.java.array_length(value))
        if value.is_object:
            for f, v in self.java.object_fields(value):
                if f[1] == name:
                    self.store = lambda new: self.java.set_field(value, f, self.fitting(new, f[2]))
                    return v
            found = self.static(self.java.class_of_object(value), name)
            if found is not None:
                return found
        raise JavaError(f"there is no field {name}")

    def element(self, value, index):
        if value.tag != "[" or index.tag not in "BSCI":
            raise JavaError("this is not an array")
        found = self.java.array(value, index.value, 1) if index.value >= 0 else []
        if not found:
            raise JavaError(f"java.lang.ArrayIndexOutOfBoundsException: {index.value}")
        kind = self.java.class_of_object(value).signature[1:]
        self.store = lambda new: self.java.set_element(value, index.value, self.fitting(new, kind))
        return found[0]

    def fitting(self, value, signature):
        if signature[0] in "L[":
            if not value.is_object:
                raise JavaError("this value has another type")
            return value
        value = self.unbox(value)
        if value.is_object:
            raise JavaError("this value has another type")
        return convert(value, signature)

    def java_class(self, name):
        r = self.java.ask(1, 2, self.java.s("L" + name.replace(".", "/") + ";"))
        if not r.i4():
            return None
        r.u1()
        return self.java.class_of(r.number("type"))

    def first(self):
        if self.at >= len(self.tokens):
            raise JavaError("the expression is not complete")
        kind, text = self.tokens[self.at]
        self.at += 1
        self.store = None
        if kind == "number":
            last = text[-1].lower()
            if text[:2].lower() == "0x":
                return self.fit("J" if last == "l" else "I", int(text.rstrip("lL"), 16))
            if last in "fd" or "." in text or "e" in text.lower():
                return Value("F" if last == "f" else "D", float(text.rstrip("fFdD")))
            return Value("J", int(text[:-1])) if last == "l" else Value("I", int(text))
        if kind in ("string", "char"):
            inside = re.sub(r"\\(u[0-9a-fA-F]{4}|.)", lambda m: chr(int(m[1][1:], 16)) if len(m[1]) == 5 else {"n": "\n", "t": "\t", "r": "\r", "0": "\0"}.get(m[1], m[1]), text[1:-1])
            return self.java.new_string(inside) if kind == "string" else Value("C", ord(inside))
        if text == "(":
            value = self.choice()
            self.expect(")")
            return value
        if kind != "name":
            raise JavaError(f"wrong expression at {text}")
        if text in ("true", "false"):
            return Value("Z", text == "true")
        if text == "null":
            return Value("L", 0)
        here = self.java.class_of(self.location[1])
        this = self.java.this(self.thread, self.frame)
        if text == "this":
            if not this:
                raise JavaError("there is no this in a static method")
            return this
        if self.accept("("):
            arguments = self.arguments()
            if self.dry:
                return Value("L", 0)
            c, m, converted = self.java.find_method(self.java.class_of_object(this) if this else here, text, arguments, static=not this)
            return self.java.call(self.thread, None if m.static else this, c, m, converted)
        for name, signature, slot, value in self.java.variables(self.thread, self.frame, self.location):
            if name == text:
                self.store = lambda new: self.java.set_variable(self.thread, self.frame, slot, self.fitting(new, signature))
                return value
        if this:
            try:
                return self.field(this, text)
            except JavaError:
                pass
        found = self.static(here, text)
        if found is not None:
            return found
        name = type_name(here.signature)
        for outer in (name, name.partition("$")[0]):
            found = self.java_class(f"{outer}${text}")
            if found:
                return found
        package = name.rpartition(".")[0]
        for full in (f"{package}.{text}" if package else text, f"java.lang.{text}", f"java.util.{text}", f"dev.bricked.{text}"):
            found = self.java_class(full)
            if found:
                return found
        if self.peek() == ".":
            return text
        raise JavaError(f"{text} is not known here")
