# SPDX-License-Identifier: Apache-2.0
"""Compile the patched Android 14 flag gate from a local frameworks/native checkout."""
from pathlib import Path
from tempfile import TemporaryDirectory
import argparse
import re
import shutil
import subprocess


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument('native', type=Path)
    args = cli.parse_args()
    relative = Path('services/surfaceflinger/Layer.cpp')
    patch = Path(__file__).resolve().with_name('auto-refresh-off.patch')
    state = (args.native / 'libs/gui/include/gui/LayerState.h').read_text()
    state = state.split('struct layer_state_t {', 1)[1].split('struct DisplayState {', 1)[0]
    with TemporaryDirectory() as work:
        target = Path(work)/relative
        target.parent.mkdir(parents=True)
        shutil.copyfile(args.native/relative, target)
        subprocess.run(['git','apply',str(patch)],cwd=work,check=True)
        body = target.read_text().split('bool Layer::isSimpleBufferUpdate(const layer_state_t& s) const {')[1]
        gate = body[:body.index('if (s.what & layer_state_t::ePositionChanged)')]
        constants = []
        for flag in sorted(set(re.findall(r'layer_state_t::(e\w+)', gate))):
            value, = re.findall(r"^\s*" + flag + r"\s*=\s*(0x[\da-fA-F']+),", state, re.M)
            constants.append(f'static constexpr uint64_t {flag} = {value};')
        harness = """
#include <cassert>
#include <cstdint>
#define ATRACE_FORMAT_INSTANT(...) ((void)0)
struct layer_state_t {
    uint64_t what;
    bool autoRefresh;
""" + '\n'.join(constants) + """
};
bool flagGate(layer_state_t mDrawingState, layer_state_t s) {
""" + gate + """
    return true;
}
int main() {
    using T=layer_state_t;
    static_assert(T::eAutoRefreshChanged == 0x100000000000ULL);
    const uint64_t veto[] = {T::eProducerDisconnect, T::eLayerChanged, T::eRelativeLayerChanged,
        T::eTransparentRegionChanged, T::eFlagsChanged, T::eBlurRegionsChanged,
        T::eLayerStackChanged, T::eReparent};
    for (unsigned bits=0; bits<4096; ++bits) {
        const bool old=bits&1, fresh=bits&2, supplied=bits&4, buffer=bits&8;
        uint64_t mask=(supplied?T::eAutoRefreshChanged:0)|(buffer?T::eBufferChanged:0);
        for (int i=0;i<8;i++) if (bits & (16u<<i)) mask |= veto[i];
        bool eligible=buffer && !(bits>>4) && (!supplied || (!old && !fresh));
        assert(flagGate({0,old},{mask,fresh})==eligible);
    }
}
"""
        source = Path(work)/'check.cpp'
        source.write_text(harness)
        exe = Path(work)/'check'
        subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror',str(source),'-o',str(exe)],check=True)
        subprocess.run([str(exe)],check=True)
    print('4096 flag combinations passed. Only the initial Layer veto was tested.')


if __name__ == '__main__':
    main()
