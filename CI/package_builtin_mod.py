#!/usr/bin/env python3

import pathlib
import shutil
import sys
import zipfile


def package_content(mod_directory: pathlib.Path) -> None:
    content_directory = mod_directory / "Content"
    if not content_directory.is_dir():
        content_directory = mod_directory / "content"

    archive_path = mod_directory / "Content.zip"

    if not content_directory.is_dir():
        raise FileNotFoundError(f"Built-in mod content directory not found: {mod_directory}")

    temporary_archive = archive_path.with_suffix(".zip.tmp")
    temporary_archive.unlink(missing_ok=True)

    try:
        with zipfile.ZipFile(temporary_archive, "w", compression=zipfile.ZIP_STORED) as archive:
            for path in sorted(content_directory.rglob("*")):
                if path.is_file():
                    archive.write(path, path.relative_to(content_directory))

        temporary_archive.replace(archive_path)
        shutil.rmtree(content_directory)
    except Exception:
        temporary_archive.unlink(missing_ok=True)
        raise

    print(f"Packaged built-in mod content into {archive_path}")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(f"Usage: {sys.argv[0]} <mod-directory>")

    package_content(pathlib.Path(sys.argv[1]))
