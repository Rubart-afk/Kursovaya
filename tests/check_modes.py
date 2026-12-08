import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory


def run(exe, *args):
    return subprocess.run([exe, *args], capture_output=True, encoding="utf-8")


def check_search(exe, archive):
    rows = ["10:00 3 120 2", "10:01 4 100 0", "10:02 3 125 1"]
    data = ("\n".join(rows) + "\n").encode("ascii")
    archive.write_bytes(data)

    result = run(exe, "--search", archive, "3")
    assert result.returncode == 0 and not result.stderr, result
    assert result.stdout.splitlines() == [rows[0], rows[2], "Найдено записей: 2"], result

    result = run(exe, "--search", archive, "42")
    assert result.returncode == 0 and not result.stderr, result
    assert result.stdout.splitlines() == ["Найдено записей: 0"], result

    for node in ("-1", "3x", "2147483648", ""):
        result = run(exe, "--search", archive, node)
        assert result.returncode != 0 and not result.stdout, result
        assert "Неверный номер узла" in result.stderr, result

    assert archive.read_bytes() == data


def main():
    if len(sys.argv) != 2:
        sys.exit("Укажите путь к исполняемому файлу программы.")

    exe = Path(sys.argv[1]).resolve(strict=True)
    with TemporaryDirectory() as tmp:
        archive = Path(tmp) / "archive.txt"
        check_search(exe, archive)

    print("Проверки дополнительных режимов прошли.")


if __name__ == "__main__":
    main()
