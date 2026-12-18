package com.termux.x11;

import android.content.Context;
import android.util.AttributeSet;
import android.widget.FrameLayout;

/**
 * Keeps its height when the window shrinks for the soft keyboard (windowSoftInputMode adjustResize), so the X screen
 * inside it keeps its size and scale. The part of it that is now below the parent's bottom edge is cut off
 * (it is under the keyboard anyway), and its height is reported as the height the keyboard covers.
 * The height is the largest one seen for the current width; {@link #reset()} forgets it (rotation, split screen).
 */
public class PinnedFrameLayout extends FrameLayout {
    public interface Listener {
        /** How many pixels of the bottom of this view are cut off by the parent (the keyboard height). */
        void onObscuredBottomChanged(int height);
    }

    private int pinnedWidth, pinnedHeight, obscuredBottom;
    private Listener listener;

    public PinnedFrameLayout(Context context) { super(context); }
    public PinnedFrameLayout(Context context, AttributeSet attrs) { super(context, attrs); }

    public void setListener(Listener listener) {
        this.listener = listener;
        if (listener != null)
            listener.onObscuredBottomChanged(obscuredBottom);
    }

    public int getObscuredBottom() { return obscuredBottom; }

    /** Forgets the pinned height: the next measure takes whatever the parent offers. */
    public void reset() {
        pinnedHeight = 0;
        requestLayout();
    }

    @Override
    protected void onMeasure(int widthMeasureSpec, int heightMeasureSpec) {
        int offered = MeasureSpec.getSize(heightMeasureSpec);
        int obscured = 0;
        if (MeasureSpec.getMode(heightMeasureSpec) == MeasureSpec.EXACTLY) {
            int width = MeasureSpec.getSize(widthMeasureSpec);
            if (width != pinnedWidth) {
                pinnedWidth = width;
                pinnedHeight = offered;
            } else if (offered > pinnedHeight)
                pinnedHeight = offered;
            obscured = pinnedHeight - offered;
            heightMeasureSpec = MeasureSpec.makeMeasureSpec(pinnedHeight, MeasureSpec.EXACTLY);
        }
        super.onMeasure(widthMeasureSpec, heightMeasureSpec);
        obscuredBottom = obscured;
    }

    private int reportedObscured;

    @Override
    protected void onLayout(boolean changed, int left, int top, int right, int bottom) {
        super.onLayout(changed, left, top, right, bottom);
        // after the children are measured, so they already have their (unchanged) size
        if (reportedObscured != obscuredBottom) {
            reportedObscured = obscuredBottom;
            if (listener != null)
                listener.onObscuredBottomChanged(obscuredBottom);
        }
    }
}
