// SPDX-License-Identifier: GPL-3.0-only
package android.app;
import android.os.Bundle;
public final class Application {
    public interface ActivityLifecycleCallbacks {
        void onActivityResumed(Activity a);
        void onActivityPaused(Activity a);
        void onActivityCreated(Activity a, Bundle b);
        void onActivityDestroyed(Activity a);
        void onActivityStarted(Activity a);
        void onActivityStopped(Activity a);
        void onActivitySaveInstanceState(Activity a, Bundle b);
    }
    public ActivityLifecycleCallbacks callback;
    public void registerActivityLifecycleCallbacks(ActivityLifecycleCallbacks cb){assert callback==null;callback=cb;}
    public void unregisterActivityLifecycleCallbacks(ActivityLifecycleCallbacks cb){ assert callback==cb; callback=null;}
}
