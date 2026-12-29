import os
import re
from pathlib import Path
import glob
import sys
import subprocess
import time
from multiprocessing import Pool

SUCCEEDED = "\033[32msucceeded\033[0m"
FAILED = "\033[31mfailed\033[0m"

build_format = '| {:32} | {:18} | {:5} | {:6} | {:6} |'
build_separator = '-' * 74


TARGET_RE = r"^\s*CFLAGS\s*\+=\s*-DGFSK_DFU_REPEATER=1\s*$"
PROFILE_MIN_RE = r"^\s*CFLAGS\s*\+=\s*-DGDFU_PROFILE_MIN=(\d+)\s*$"


def profile_min(board):
    # Lowest band the board supports (default 1); CI derives the same range.
    match = re.search(PROFILE_MIN_RE, Path("src/boards", board, "board.mk").read_text(), re.M)
    return int(match.group(1)) if match else 1


def build_board(target):
    board, profile = target
    # profile None = Companion Bootloader image (runtime profile selection).
    if profile is None:
        flags = ["GFSK_DFU_COMPANION=1"]
        build_glob = f'_build/build-{board}-proxy-*/*.out'
        label = f'{board}_companion'
    else:
        flags = ["GFSK_DFU_REPEATER=1", f"GDFU_PROFILE={profile}"]
        build_glob = f'_build/build-{board}-gfsk-profile{profile}-*/*.out'
        label = f'{board}_{(433, 868, 915)[profile - 1]}'
    start_time = time.monotonic()
    make_result = subprocess.run(["make", "-j", "BOARD={}".format(board), *flags, "all"],
                                 stdout=subprocess.PIPE,
                                 stderr=subprocess.STDOUT)
    if make_result.returncode == 0:
        make_result = subprocess.run(
            ["make", f"BOARD={board}", *flags, "copy-artifact"],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    build_duration = time.monotonic() - start_time

    flash_size = "-"
    sram_size = "-"
    succeeded = 0

    if make_result.returncode == 0:
        succeeded = 1
        out_file = glob.glob(build_glob)[0]
        size_output = subprocess.run('size {}'.format(out_file), shell=True, stdout=subprocess.PIPE).stdout.decode(
            "utf-8")
        size_list = size_output.split('\n')[1].split('\t')
        flash_size = int(size_list[0])
        sram_size = int(size_list[1]) + int(size_list[2])

    print(build_format.format(label, SUCCEEDED if succeeded else FAILED, "{:.2f}s".format(build_duration), flash_size,
                              sram_size))

    if make_result.returncode != 0:
        print(make_result.stdout.decode("utf-8"))

    return succeeded


if __name__ == '__main__':
    # remove build folder first
    subprocess.run("rm -rf _build/", shell=True)

    # Only boards that have the GFSK profile (opt-in in board.mk)
    all_boards = []
    for entry in os.scandir("src/boards"):
        board_mk = Path(entry.path, "board.mk")
        # Same rule as the CI matrix grep (.github/workflows/githubci.yml)
        if board_mk.is_file():
            text = board_mk.read_text()
            if re.search(TARGET_RE, text, re.M) or re.search(r"^\s*GDFU_PROXY_BOARD\s*=\s*1\s*$", text, re.M):
                all_boards.append(entry.name)
    all_boards.sort()

    print(build_separator)
    print(build_format.format('Board', '\033[39mResult\033[0m', 'Time', 'Flash', 'SRAM'))
    print(build_separator)

    success_count = 0
    total_time = time.monotonic()

    targets = [(board, profile) for board in all_boards for profile in range(profile_min(board), 4)
               if re.search(TARGET_RE, Path("src/boards", board, "board.mk").read_text(), re.M)]
    # Same rule as the CI workflow: GDFU_PROXY_BOARD = 1 in board.mk.
    targets += [(board, None) for board in all_boards
                if re.search(r"^\s*GDFU_PROXY_BOARD\s*=\s*1\s*$", Path("src/boards", board, "board.mk").read_text(), re.M)]
    with Pool(processes=os.cpu_count()) as pool:
        success_count = sum(pool.map(build_board, targets))

    total_time = time.monotonic() - total_time
    fail_count = len(targets) - success_count

    # Build Summary
    print(build_separator)
    print(
        "Build Summary: {} {}, {} {} and took {:.2f}s".format(success_count, SUCCEEDED, fail_count, FAILED, total_time))
    print(build_separator)

    sys.exit(fail_count)
