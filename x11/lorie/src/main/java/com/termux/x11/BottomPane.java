package com.termux.x11;

import android.app.Activity;
import android.view.View;

/**
 * A view the host app shows below the X screen (pemuemu: its terminal). The X screen's Activity
 * creates it through {@link LorieApp#bottomPane} and forwards its own lifecycle to it.
 */
public interface BottomPane {
    interface Factory { BottomPane create(Activity host); }

    View getView();
    void onStart();
    void onStop();
    void onDestroy();
    /** Result of a permission request the pane made through the host Activity. */
    void onRequestPermissionsResult(int requestCode);
}
