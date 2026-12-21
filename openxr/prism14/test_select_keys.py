# SPDX-License-Identifier: GPL-3.0-only
"""Exercise the embedded key handlers with a tiny host event source."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

HERE = Path(__file__).resolve().parent

# Keep the key methods unchanged and stub just the Android callbacks.
PREFIX = """
class KeyTest {
    boolean active=true, closed, focus=true;
    KeyTest owner=this;
    boolean hasWindowFocus() { return focus; }
    static class Log { static void i(String tag,String msg) {} }
    static class View {}
    static class MotionEvent {
        static final int ACTION_DOWN=0, ACTION_UP=1, ACTION_CANCEL=3;
        final int action;
        MotionEvent(int value) { action=value; }
        int getActionMasked() { return action; }
    }
    static class KeyEvent {
        static final int KEYCODE_DPAD_CENTER=23, KEYCODE_BUTTON_A=96, KEYCODE_ENTER=66;
        static final int ACTION_DOWN=0, ACTION_UP=1;
        final int action;
        KeyEvent(int value) { action=value; }
        boolean isCanceled() { return action<0; }
        int getAction() { return action; }
    }
"""

SUFFIX = """
    public static void main(String[] args) {
        KeyTest source=new KeyTest();
        KeyEvent down=new KeyEvent(0), up=new KeyEvent(1);
        assert !source.onKey(null,96,down);
        source.keyTest=true;
        assert !source.onKey(null,4,down);
        assert source.onKey(null,96,down);
        assert source.onKey(null,96,down);  // auto repeat
        assert source.onKey(null,66,down);  // second key
        assert source.onKey(null,96,up);
        assert source.pollSelect();
        assert source.pollSelect();
        assert source.onKey(null,66,up);
        assert !source.pollSelect();
        for(int i=0;i<3;++i) {
            assert source.onKey(null,23,down);
            assert source.onKey(null,23,up);
        }
        for(int i=0;i<3;++i) {
            assert source.pollSelect();
            assert !source.pollSelect();
        }
        assert !source.pollSelect();
        assert source.onKey(null,96,down);
        source.onFocusChange(null,false);
        assert !source.pollSelect();
        assert source.onKey(null,96,down);
        assert source.onKey(null,96,new KeyEvent(-1));
        assert !source.pollSelect();
        assert source.onTouch(null,new MotionEvent(0));
        assert source.onTouch(null,new MotionEvent(1));
        assert source.pollSelect();
        assert !source.pollSelect();
        assert source.onTouch(null,new MotionEvent(0));
        assert source.onTouch(null,new MotionEvent(3));
        assert !source.pollSelect();
        source.focus=false;
        assert !source.onKey(null,96,down);
        assert !source.pollSelect();
        source.focus=true;
        assert source.onKey(null,96,down);
        source.closed=true;
        assert !source.pollSelect();
    }
}
"""


class KeyHandlerTest(unittest.TestCase):
    @unittest.skipUnless('JAVA_HOME' in os.environ, 'requires JDK')
    def test_taps(self):
        s = (HERE/'RuntimeSurface.java').read_text()
        fields = s[s.index('    private volatile boolean keyTest;'):s.index('    public void enableKeyTest')]
        code = s[s.index('    private synchronized void resetKeys()'):s.index('    public RuntimeSurface(')]
        tools = Path(os.environ['JAVA_HOME'])/'bin'
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder)/'KeyTest.java'
            src.write_text(PREFIX + fields + code.replace('@Override ', '') + SUFFIX)
            subprocess.run([tools/'javac', '--release', '8', src], check=True)
            subprocess.run([tools/'java', '-ea', '-cp', folder, 'KeyTest'], check=True)
