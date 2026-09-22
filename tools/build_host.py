#!/usr/bin/env python3
"""Build and test the host pipeline using a disposable work root.

No compiler or SDK is installed by this script.  Generated files and logs are
written below NFSMW_PORT_WORK_ROOT, which defaults to the sibling disposable
directory D:/Pryectos PSVITA/.nfsmw-work.
"""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import subprocess
import sys


DEFAULT_WORK_ROOT = Path(r"D:\Pryectos PSVITA\.nfsmw-work")
VS_ROOT = Path(r"D:\DevTools\VisualStudio\2022\Community")
MSVC_ROOT = VS_ROOT / "VC/Tools/MSVC/14.44.35207"
SDK_ROOT = Path(r"C:\Program Files (x86)\Windows Kits\10")
SDK_VERSION = "10.0.26100.0"
CMAKE_ROOT = VS_ROOT / "Common7/IDE/CommonExtensions/Microsoft/CMake"


def slash(path: Path) -> str:
    return path.as_posix()


def run_logged(command: list[str], env: dict[str, str], log: Path) -> None:
    log.parent.mkdir(parents=True, exist_ok=True)
    print("$", " ".join(command))
    result = subprocess.run(
        command,
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        errors="replace",
    )
    log.write_text(result.stdout, encoding="utf-8")
    print(result.stdout, end="")
    if result.returncode != 0:
        raise SystemExit(
            f"El comando falló ({result.returncode}); revisa {log}"
        )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--build-name",
        default="host-debug",
        help="subdirectorio dentro de NFSMW_PORT_WORK_ROOT",
    )
    parser.add_argument(
        "--source",
        type=Path,
        default=Path(__file__).resolve().parents[1],
        help="raíz del repositorio que se va a compilar",
    )
    args = parser.parse_args()

    work_root = Path(
        os.environ.get("NFSMW_PORT_WORK_ROOT", str(DEFAULT_WORK_ROOT))
    ).expanduser().resolve()
    source = args.source.resolve()
    build = (work_root / args.build_name).resolve()
    if source == build or source in build.parents:
        raise SystemExit("El build no puede estar dentro de la raíz del código")

    vc_bin = MSVC_ROOT / "bin/Hostx64/x64"
    sdk_bin = SDK_ROOT / "bin" / SDK_VERSION / "x64"
    include = [
        MSVC_ROOT / "include",
        SDK_ROOT / "Include" / SDK_VERSION / "ucrt",
        SDK_ROOT / "Include" / SDK_VERSION / "shared",
        SDK_ROOT / "Include" / SDK_VERSION / "um",
        SDK_ROOT / "Include" / SDK_VERSION / "winrt",
    ]
    library = [
        MSVC_ROOT / "lib/x64",
        SDK_ROOT / "Lib" / SDK_VERSION / "ucrt/x64",
        SDK_ROOT / "Lib" / SDK_VERSION / "um/x64",
    ]
    cmake = Path(os.environ.get("NFSMW_CMAKE", str(CMAKE_ROOT / "CMake/bin/cmake.exe")))
    ninja = Path(os.environ.get("NFSMW_NINJA", str(CMAKE_ROOT / "Ninja/ninja.exe")))
    rc = sdk_bin / "rc.exe"
    mt = sdk_bin / "mt.exe"
    compiler = vc_bin / "cl.exe"

    env = os.environ.copy()
    env["VSLANG"] = "1033"
    env["PATH"] = str(vc_bin) + os.pathsep + env.get("PATH", "")
    env["INCLUDE"] = ";".join(str(path) for path in include)
    env["LIB"] = ";".join(str(path) for path in library)
    work_root.mkdir(parents=True, exist_ok=True)

    configure = [
        slash(cmake),
        "--fresh",
        "-S",
        slash(source),
        "-B",
        slash(build),
        "-G",
        "Ninja",
        f"-DCMAKE_MAKE_PROGRAM={slash(ninja)}",
        f"-DCMAKE_CXX_COMPILER={slash(compiler)}",
        f"-DCMAKE_RC_COMPILER={slash(rc)}",
        f"-DCMAKE_MT={slash(mt)}",
        "-DCMAKE_BUILD_TYPE=Debug",
    ]
    run_logged(configure, env, build / "configure.log")
    run_logged(
        [slash(cmake), "--build", slash(build), "--parallel", "4"],
        env,
        build / "build.log",
    )
    run_logged(
        [
            slash(CMAKE_ROOT / "CMake/bin/ctest.exe"),
            "--test-dir",
            slash(build),
            "--output-on-failure",
        ],
        env,
        build / "test.log",
    )
    print(f"NFSMW_PORT_WORK_ROOT={work_root}")
    print(f"Build validado: {build}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
