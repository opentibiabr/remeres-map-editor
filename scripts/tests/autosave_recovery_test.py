#!/usr/bin/env python3
"""Build and run the autosave recovery folder test against every state a crash can leave.

autosave_recovery_test.cpp writes recovery copies, leaves the .tmp and .old folders in each
interrupted state, runs the swap repair and the scan the start-up recovery uses
(AutosaveFolder::findRecoverableCopies, called by AutosaveManager::OfferRecovery), and reads
back the map, spawn, npc, house and zone files of the copy that would be offered. It also
checks that copies with a missing or cut-short file are not offered.

Needs a C++20 compiler and wx-config for wxWidgets (only the base library is linked).
"""

import argparse
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
WX_CONFIG = None
CXX = None


def find_tool(explicit, environment, names):
    if explicit:
        return explicit
    if os.environ.get(environment):
        return os.environ[environment]
    for name in names:
        path = shutil.which(name)
        if path:
            return path
    return None


class AutosaveRecoveryTest(unittest.TestCase):
    def test_interrupted_copies_recover_with_their_side_files(self):
        wx_config = find_tool(WX_CONFIG, "WX_CONFIG", ["wx-config"])
        cxx = find_tool(CXX, "CXX", ["c++", "g++", "clang++"])
        if not wx_config or not cxx:
            self.skipTest("needs wx-config and a C++ compiler")

        flags = subprocess.check_output([wx_config, "--cxxflags", "base"], text=True)
        libs = subprocess.check_output([wx_config, "--libs", "base"], text=True)
        with tempfile.TemporaryDirectory(prefix="rme-autosave-test-") as work:
            binary = Path(work) / "autosave_recovery_test"
            build = subprocess.run(
                [cxx, *shlex.split(cxx_args()), "-std=c++20",
                 *shlex.split(flags),
                 str(ROOT / "scripts/tests/autosave_recovery_test.cpp"),
                 str(ROOT / "source/autosave_folder.cpp"),
                 "-o", str(binary),
                 *shlex.split(libs)],
                capture_output=True, text=True,
            )
            self.assertEqual(build.returncode, 0, build.stdout + build.stderr)

            copies = Path(work) / "copies"
            copies.mkdir()
            run = subprocess.run([str(binary), str(copies)], capture_output=True, text=True, timeout=120)
            print(run.stdout, end="")
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("all checks passed", run.stdout)


def cxx_args():
    return os.environ.get("CXXFLAGS", "")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--wx-config", help="wx-config to use (default: $WX_CONFIG or wx-config on PATH)")
    parser.add_argument("--cxx", help="C++ compiler to use (default: $CXX, c++, g++ or clang++)")
    arguments, unittest_arguments = parser.parse_known_args()
    WX_CONFIG = arguments.wx_config
    CXX = arguments.cxx
    unittest.main(argv=[__file__, *unittest_arguments])
