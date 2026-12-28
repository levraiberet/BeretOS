"""Petit écrivain cpio « newc » : ajoute une clé SSH jetable à un initramfs d'essai."""


def _entry(name, mode, data=b"", ino=0):
    n = name.encode() + b"\0"
    fields = [ino, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(n), 0]
    head = b"070701" + b"".join(b"%08X" % f for f in fields)
    blob = head + n
    blob += b"\0" * (-len(blob) % 4)
    blob += data
    blob += b"\0" * (-len(blob) % 4)
    return blob


def archive(files, dirs=()):
    """files : {chemin: (mode, octets)} ; dirs : [(chemin, mode)]."""
    out, ino = b"", 1
    for name, mode in dirs:
        out += _entry(name, 0o040000 | mode, ino=ino)
        ino += 1
    for name, (mode, data) in files.items():
        out += _entry(name, 0o100000 | mode, data, ino=ino)
        ino += 1
    out += _entry("TRAILER!!!", 0)
    return out + b"\0" * (-len(out) % 512)
