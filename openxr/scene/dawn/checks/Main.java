package org.gorevival.dawnproof;
import android.app.Activity;
import android.os.Bundle;
public final class Main extends Activity {
  static { System.loadLibrary("proof"); }
  private static native void go(boolean vulkan);
  public void onCreate(Bundle state) {
    super.onCreate(state);
    final boolean vulkan=getIntent().getBooleanExtra("vulkan", false);
    new Thread(() -> { go(vulkan); runOnUiThread(this::finish); }).start();
  }
}
