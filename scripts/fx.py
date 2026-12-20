import re


def cook(source):
    changes = []
    out = bytearray(source)
    systems = list(re.finditer(rb"FX_SYSTEM_DATA:", source))
    for i, system in enumerate(systems):
        start = system.start()
        end = systems[i + 1].start() if i + 1 < len(systems) else len(source)
        body = source[start:end]
        name = re.search(rb"^NAME: ([^\r\n]+)", body, re.M).group(1).decode()
        key = name.lower()
        factor = (
            0.45
            if key.startswith("explosion_") or key == "wallbust"
            else 0.60
            if key.startswith("fire") or key in ("flame", "molotov_flame")
            else 0.50
            if key.startswith("smoke")
            or key
            in (
                "riot_smoke",
                "ws_factorysmoke",
                "heli_dust",
                "overheat_car",
                "overheat_car_electric",
            )
            else None
        )
        if factor is None:
            continue
        for block in re.finditer(
            rb"FX_INFO_EMRATE_DATA:(.*?)(?=FX_INFO_|FX_PRIM_|\Z)", body, re.S
        ):
            for value in re.finditer(rb"(?<=VAL: )([0-9]+\.[0-9]+)", block.group(1)):
                old = float(value.group())
                new = min(old, max(1.0, old * factor)) if old else 0
                if new == old:
                    continue
                at = start + block.start(1) + value.start()
                token = f"{new:.3f}".encode().rjust(len(value.group()))
                assert len(token) == len(value.group())
                out[at : at + len(token)] = token
                changes.append(dict(system=name, offset=at, before=old, after=new))
    assert len(out) == len(source) and len(changes) > 30
    return bytes(out), changes
