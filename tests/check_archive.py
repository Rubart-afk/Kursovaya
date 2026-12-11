import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory


def run(exe, source, archive, lines):
    source.write_text("\n".join(lines) + "\n", encoding="ascii")
    return subprocess.run(
        [exe, source, archive], capture_output=True, encoding="utf-8", timeout=5
    )


def main():
    if len(sys.argv) != 2:
        sys.exit("Укажите путь к исполняемому файлу программы.")

    exe = Path(sys.argv[1]).resolve(strict=True)
    first = ["22:00 1 120 0"] * 29 + ["23:00 1 120 0"]
    second = ["23:45 1 120 0"] * 29 + ["00:00 1 120 0", "00:45 2 120 0"]
    rest = ["02:00 3 120 1", "02:05 3 120 1"]

    with TemporaryDirectory() as tmp:
        folder = Path(tmp)
        source = folder / "events.txt"
        archive = folder / "archive.txt"
        result = run(exe, source, archive, first + ["", " " * 256, "25:00 1 0 0"] + second + rest)

        assert result.returncode == 0, result.stderr
        assert result.stderr.startswith("Строка 33:"), result.stderr
        assert len(result.stderr.splitlines()) == 1, result.stderr
        expected = "22:00 1 120 0\n23:45 1 120 0\n00:45 2 120 0\n"
        assert archive.read_text(encoding="ascii") == expected
        assert result.stdout.splitlines() == rest + [
            "Прошло минут в текущей порции: 5",
            "Последняя порция записана на строке 64.",
            "Получено сообщений: 64",
            "Ошибочных сообщений: 1",
            "Корректных событий: 63",
            "Удалено дубликатов: 58",
            "Записано в архив: 3",
            "Осталось в буфере: 2",
        ], result.stdout

        result = run(exe, source, archive, first[:-1] + ["22:59 1 120 0"])
        assert result.returncode == 0 and not result.stderr, result.stderr
        assert archive.read_text(encoding="ascii") == expected
        assert "Осталось в буфере: 30" in result.stdout, result.stdout

        result = run(exe, source, archive, [])
        assert result.returncode == 0 and not result.stderr, result.stderr
        assert "Получено сообщений: 0" in result.stdout, result.stdout
        assert "Осталось в буфере: 0" in result.stdout, result.stdout
        assert archive.read_text(encoding="ascii") == expected

        result = run(exe, source, folder / "missing" / "archive.txt", first)
        assert result.returncode != 0, result
        assert "Не удалось записать архив" in result.stderr, result.stderr
        assert "Записано в архив" not in result.stdout, result.stdout

        unique = [f"22:00 {i} 120 0" for i in range(29)] + ["23:00 29 120 0"]
        alias = folder / "same-file.txt"
        alias.hardlink_to(source)
        paths = [source, f"{folder}/./{source.name}", alias]
        for path in paths:
            result = run(exe, source, path, unique)
            assert result.returncode != 0, result
            assert "Файл событий и архив должны быть разными" in result.stderr, result.stderr
            assert not result.stdout, result.stdout
            assert source.read_text(encoding="ascii").splitlines() == unique

    print("Проверки архивации прошли.")


if __name__ == "__main__":
    main()
