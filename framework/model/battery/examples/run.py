#!/usr/bin/env python3
# Copyright (C) 2026 HiHope Open Source Organization .
# Licensed under the Apache License, Version 2.0 (the "License");
# you may not use this file except in compliance with the License.
# You may obtain a copy of the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS,
# WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
# See the License for the specific language governing permissions and
# limitations under the License.

"""Run the battery examples through the shared host harness."""
import argparse
from pathlib import Path
import subprocess
import sys

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--mode', default='all', help='all, both, observe, control, psy, psy-source, psy-mixed, psy-export')
    args = parser.parse_args()
    runner = Path(__file__).resolve().parents[1] / 'test/host/run.py'
    sys.exit(subprocess.call([sys.executable, runner, '--module', 'examples', '--example-mode', args.mode]))
