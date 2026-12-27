"""Exercise the real editor's Run keys in an isolated host REPL."""
import os
from pathlib import Path
import pty
import select
import subprocess
import tempfile
import time

default_binary = Path(__file__).resolve().parent / "build" / "mmbasic_test"
binary = Path(os.environ.get("BINARY", default_binary)).resolve()


def expect(fd, marker):
    output = bytearray()
    deadline = time.monotonic() + 5
    while marker not in output:
        if not select.select([fd], [], [], max(0, deadline - time.monotonic()))[0]:
            raise AssertionError(f"Expected {marker!r}, got {output[-300:]!r}")
        output.extend(os.read(fd, 8192))


def check(mode, key, expected):
    with tempfile.TemporaryDirectory() as root:
        Path(root, "test.bas").write_text('Print "ENGINE="; MM.Info(Compile)\n')
        master, slave = pty.openpty()
        try:
            env = dict(os.environ, HOME=root, MMBASIC_OPTIONS=str(Path(root, "options.ini")))
            process = subprocess.Popen(
                [binary, "--repl"], cwd=root, env=env, stdin=slave, stdout=slave, stderr=slave
            )
            try:
                expect(master, b"> ")
                for command in (b"option compile " + mode, b'load "test.bas"'):
                    os.write(master, command + b"\r")
                    expect(master, b"> ")
                os.write(master, b"edit\r")
                expect(master, b"F2:Run")
                # Add a space to exercise the save path before running.
                os.write(master, b" " + key)
                expect(master, b"ENGINE=" + expected)
            finally:
                process.kill()
                process.wait()
        finally:
            os.close(master)
            os.close(slave)


if __name__ == "__main__":
    for mode, engine in [(b"on", b"VM"), (b"shadow", b"VM"), (b"off", b"OFF")]:
        for key in (b"\x1bOQ", b"\x17"):  # F2, Ctrl-W
            check(mode, key, engine)
    print("Editor Run passed for F2 and Ctrl-W with OPTION COMPILE ON, SHADOW and OFF")
