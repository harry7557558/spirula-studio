"""Run with: python tools/tests/test_build_develop.py bash (or cmd.exe).
On Windows, pass the path to Git Bash to exercise the Bash wrapper.
"""

import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

REPO = Path(__file__).resolve().parents[2]
QUOTED_PATH = "build artifacts/inside --app-only with spaces/path=1/app--app-only"
PROJECT = """\
cmake_minimum_required(VERSION 3.18)
project(WrapperProbe NONE)
file(GENERATE OUTPUT input.txt CONTENT "${VP_TEST_PATH}")
if(VP_WARN)
    set(warn COMMAND "${CMAKE_COMMAND}" -E echo "wrapper-probe: warning: deliberate warning")
endif()
if(VP_FAIL)
    set(fail COMMAND "${CMAKE_COMMAND}" -E false)
endif()
add_custom_target(spirula ALL
    COMMAND "${CMAKE_COMMAND}" -E copy input.txt app-built.txt
    ${warn} ${fail} VERBATIM)
add_custom_target(parity_probe ALL
    COMMAND "${CMAKE_COMMAND}" -E touch parity-built.txt VERBATIM)
include("${CMAKE_CURRENT_SOURCE_DIR}/../checkout/cmake/SsChecks.cmake")
"""


def check(shell, scratch):
    cmd = Path(shell).stem.lower() == "cmd"
    wrapper = "build_develop.bat" if cmd else "build_develop.bash"
    launcher = [shell, "/d", "/c", ".\\" + wrapper] if cmd else [shell, wrapper]
    checkout = scratch / "checkout"
    # Keep the Bash checks runnable when Git for Windows defaults to autocrlf.
    subprocess.run(["git", "clone", "--quiet", "--shared", "-c", "core.autocrlf=false",
                    "--", str(REPO), str(checkout)], check=True, timeout=120)
    shutil.copy2(REPO / "cmake/SsChecks.cmake", checkout / "cmake/SsChecks.cmake")
    if cmd:
        shutil.copy2(REPO / wrapper, checkout / wrapper)
    else:
        (checkout / wrapper).write_bytes((REPO / wrapper).read_bytes().replace(b"\r\n", b"\n"))
    project = scratch / "wrapper project"
    project.mkdir()
    (project / "CMakeLists.txt").write_text(PROJECT, encoding="utf-8")
    build = checkout / ("build" if sys.platform == "darwin" else "build_vulkan")
    app = build / "app-built.txt"
    parity = build / "parity-built.txt"

    def run(*args, failure=None):
        command = [*launcher, "-DSS_BACKEND=vulkan", "-S", project.as_posix(),
                   "-DVP_TEST_PATH:STRING=" + QUOTED_PATH, *args]
        proc = subprocess.run(command, cwd=checkout, timeout=600, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, encoding="utf-8", errors="replace")
        if failure is None:
            assert proc.returncode == 0, proc.stdout
        else:
            assert proc.returncode != 0 and failure in proc.stdout, proc.stdout
            assert "Build complete:" not in proc.stdout, proc.stdout

    run("--app-only", "--warnings-at-end", "--allow-warnings", "--app-only", "-DVP_WARN=ON")
    assert app.read_text(encoding="utf-8") == QUOTED_PATH
    assert not parity.exists()
    run("--allow-warnings", "--allow-warnings", "--warnings-at-end", "--app-only")
    assert not parity.exists()

    app.unlink()
    run("--warnings-at-end", "--app-only", "--warnings-at-end",
        failure="Build finished with warnings; failing it.")
    assert app.read_text(encoding="utf-8") == QUOTED_PATH
    assert not parity.exists()

    run("-DVP_WARN=OFF")
    assert parity.is_file()
    assert app.read_text(encoding="utf-8") == QUOTED_PATH

    guard = checkout / "src/core/wrapper_winmacro_probe.cpp"
    guard.write_text("int CreateWindow;\n", encoding="utf-8")
    run("--app-only", failure=guard.name)
    guard.unlink()
    run("--app-only", "-DVP_FAIL=ON", failure="ninja: build stopped:")
    run("--app-only", "-DVP_FAIL=OFF")
    print(f"{wrapper}: app-only, warning precedence, default targets, quoted path and failures passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("shell", help="Bash executable or cmd.exe")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="spirula-wrapper-") as scratch:
        check(args.shell, Path(scratch))
