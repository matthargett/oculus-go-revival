"""A HID report descriptor walker, written from the HID 1.11 specification
(section 6.2.2, items) and nothing else in this package. It shares no table
with the C packer: what it says about a report comes from the descriptor.
"""
import collections

Field = collections.namedtuple(
    "Field", "kind report bit size usage logical_min logical_max constant variable")

INPUT, OUTPUT, FEATURE = "input", "output", "feature"
_MAIN = {0x8: INPUT, 0x9: OUTPUT, 0xB: FEATURE}


def _signed(data):
    return int.from_bytes(data, "little", signed=True) if data else 0


def _unsigned(data):
    return int.from_bytes(data, "little") if data else 0


def walk(descriptor):
    """Returns the fields of every report, with bit offsets that count
    from the start of the report data (after the id byte, if any)."""
    descriptor = bytes(descriptor)
    fields = []
    offsets = collections.Counter()
    state = {"page": 0, "min": 0, "max": 0, "size": 0, "count": 0, "report": 0}
    stack = []
    usages, usage_range = [], [None, None]
    at = 0
    while at < len(descriptor):
        prefix = descriptor[at]
        if prefix == 0xFE:  # long item: skipped whole
            at += 3 + descriptor[at + 1]
            continue
        size = (0, 1, 2, 4)[prefix & 3]
        kind, tag = prefix >> 2 & 3, prefix >> 4
        data = descriptor[at + 1:at + 1 + size]
        at += 1 + size
        if kind == 1:  # global
            if tag == 0x0:
                state["page"] = _unsigned(data)
            elif tag == 0x1:
                state["min"] = _signed(data)
            elif tag == 0x2:
                # A maximum below the minimum was written as unsigned.
                state["max"] = _signed(data)
                if state["max"] < state["min"]:
                    state["max"] = _unsigned(data)
            elif tag == 0x7:
                state["size"] = _unsigned(data)
            elif tag == 0x8:
                state["report"] = _unsigned(data)
            elif tag == 0x9:
                state["count"] = _unsigned(data)
            elif tag == 0xA:
                stack.append(dict(state))
            elif tag == 0xB:
                state = stack.pop()
        elif kind == 2:  # local
            value = _unsigned(data)
            if size < 4:
                value |= state["page"] << 16
            if tag == 0x0:
                usages.append(value)
            elif tag == 0x1:
                usage_range[0] = value
            elif tag == 0x2:
                usage_range[1] = value
        elif kind == 0:  # main
            if tag in _MAIN:
                flags = _unsigned(data)
                names = list(usages)
                if usage_range[0] is not None and usage_range[1] is not None:
                    names += range(usage_range[0], usage_range[1] + 1)
                key = (_MAIN[tag], state["report"])
                for index in range(state["count"]):
                    # The last usage repeats when there are fewer than fields.
                    usage = names[min(index, len(names) - 1)] if names else None
                    fields.append(Field(
                        _MAIN[tag], state["report"], offsets[key], state["size"], usage,
                        state["min"], state["max"], bool(flags & 1), bool(flags & 2)))
                    offsets[key] += state["size"]
            usages, usage_range = [], [None, None]
    return fields


def report_bytes(fields, kind, report):
    """Length of a report in bytes, counting the id byte when ids are used."""
    bits = max((f.bit + f.size for f in fields if f.kind == kind and f.report == report),
               default=None)
    if bits is None:
        return None
    numbered = any(f.report for f in fields)
    return (bits + 7) // 8 + (1 if numbered else 0)


def decode(fields, data):
    """Usage -> value for the variable input fields of one report. Signed
    when the descriptor declares a negative minimum."""
    data = bytes(data)
    numbered = any(f.report for f in fields)
    report = data[0] if numbered else 0
    body = int.from_bytes(data[1:] if numbered else data, "little")
    values = {}
    for field in fields:
        if field.kind != INPUT or field.report != report or field.constant:
            continue
        if field.usage is None or not field.variable:
            continue
        raw = body >> field.bit & (1 << field.size) - 1
        if field.logical_min < 0 and raw >> (field.size - 1):
            raw -= 1 << field.size
        values.setdefault(field.usage, raw)
    return values
