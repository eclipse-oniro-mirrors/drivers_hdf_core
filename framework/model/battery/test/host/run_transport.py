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

"""Run HDI provider/backend transport tests with only the public battery protocol."""
from pathlib import Path
import os
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = next(p for p in HERE.parents if (p / 'drivers/hdf_core').is_dir())
WORK = Path(tempfile.mkdtemp(prefix='hdf-battery-port-'))
shim = WORK / 'shim'
(shim / 'hilog').mkdir(parents=True)
(shim / 'hilog/log.h').write_text(''.join('#define HILOG_' + level + '(...) ((void)0)\n' for level in ['DEBUG', 'INFO', 'WARN', 'ERROR']))

# Keep the same battery header boundary as the HDI client build.
paths = ['drivers/hdf_core/framework/model/battery/include/protocol',
         'drivers/hdf_core/interfaces/inner_api/utils', 'drivers/hdf_core/interfaces/inner_api/core',
         'drivers/hdf_core/interfaces/inner_api/host/shared', 'drivers/hdf_core/interfaces/inner_api/osal/shared',
         'drivers/hdf_core/interfaces/inner_api/osal/uhdf', 'drivers/hdf_core/framework/core/common/include/host',
         'drivers/hdf_core/framework/core/shared/include', 'drivers/hdf_core/framework/utils/include',
         'drivers/hdf_core/framework/utils/src/hcs_parser', 'drivers/hdf_core/framework/include/platform',
         'drivers/peripheral/battery/interfaces/hdi_service/include', 'third_party/bounds_checking_function/include']
flags = ['-D__USER__', '-Wall', '-Wextra', '-Werror', '-g', '-pthread', '-fsanitize=address,undefined',
         '-fno-omit-frame-pointer', '-I' + str(shim)] + ['-I' + str(ROOT / p) for p in paths]
common = [ROOT / 'drivers/hdf_core/framework/utils/src' / (p + '.c') for p in ['hdf_sbuf', 'hdf_sbuf_impl_raw']]
common += [HERE / 'common.c']
objects = []
for source in common:
    obj = WORK / (source.stem + '.o')
    raw_only = ['-D__LITEOS__'] if source.stem == 'hdf_sbuf' else []
    subprocess.run(['gcc', '-std=gnu11'] + flags + raw_only + ['-c', str(source), '-o', str(obj)], check=True)
    objects.append(str(obj))
backend = ROOT / 'drivers/peripheral/battery/interfaces/hdi_service/src'
# The target build generates this header from drivers/interface/battery/v2_0/Types.idl.
# Keep the host suite usable before the first product build as well.
types = ROOT / 'out/wukong100/gen/drivers/interface/battery'
if not (types / 'v2_0/types.h').is_file():
    types = shim
    (types / 'v2_0').mkdir()
    (types / 'v2_0/types.h').write_text('''#pragma once
#include <cstdint>
#include <string>
namespace OHOS::HDI::Battery::V2_0 {
enum ChargingLimitType : int32_t { TYPE_CURRENT = 0, TYPE_VOLTAGE };
struct ChargingLimit { ChargingLimitType type; std::string protocol; int32_t value; };
}
''')
flags += ['-I' + str(types)]
subprocess.run(['g++', '-std=c++17'] + flags + [str(HERE / 'transport_test.cpp'),
    str(backend / 'hdf_battery_provider.cpp'), str(backend / 'hdf_battery_data_adapter.cpp'),
    str(backend / 'hdf_battery_backend.cpp')] + objects +
    ['-o', str(WORK / 'transport_test')], check=True)
env = {**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'}
subprocess.run([str(WORK / 'transport_test')], env=env, check=True, timeout=30)
print('Test artifacts:', WORK)
