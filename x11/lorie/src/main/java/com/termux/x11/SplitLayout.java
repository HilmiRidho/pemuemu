package com.termux.x11;

import android.annotation.SuppressLint;
import android.content.Context;
import android.util.AttributeSet;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;

/**
 * Three children, top to bottom: the X screen, a drag handle, the bottom pane (terminal).
 * Dragging the handle changes how the height is shared; the share is kept when the height changes
 * (soft keyboard, rotation), so both parts always stay at least {@code MIN_PART_DP} high.
 */
public class SplitLayout extends ViewGroup {
    public interface Listener {
        /** The handle is being dragged (true) or was released (false). */
        void onDragging(boolean dragging);
        /** Share of the height the bottom pane gets, after the drag ended. */
        void onFractionChanged(float bottomFraction);
    }

    private static final int MIN_PART_DP = 72;
    private static final float MIN_FRACTION = 0.05f, MAX_FRACTION = 0.95f;

    private View top, handle, bottom;
    private float bottomFraction = 0.4f;
    private Listener listener;
    private boolean collapsed;      // no X screen yet: the bottom pane gets all the room but a small strip on top
    private float grabOffset;       // finger position inside the handle when the drag started

    public SplitLayout(Context c) { super(c); }
    public SplitLayout(Context c, AttributeSet a) { super(c, a); }
    public SplitLayout(Context c, AttributeSet a, int s) { super(c, a, s); }

    public void setListener(Listener l) { listener = l; }

    /** While collapsed the X screen is only a strip (it must keep a size: its surface needs one to connect). */
    public void setCollapsed(boolean c) {
        if (collapsed == c) return;
        collapsed = c;
        requestLayout();
    }

    public float getBottomFraction() { return bottomFraction; }

    public void setBottomFraction(float f) {
        bottomFraction = Math.max(MIN_FRACTION, Math.min(MAX_FRACTION, f));
        requestLayout();
    }

    @Override
    @SuppressLint("ClickableViewAccessibility")
    protected void onFinishInflate() {
        super.onFinishInflate();
        top = getChildAt(0);
        handle = getChildAt(1);
        bottom = getChildAt(2);
        handle.setOnTouchListener((v, e) -> onHandleTouch(e));
    }

    private int minPart() {
        return Math.round(MIN_PART_DP * getResources().getDisplayMetrics().density);
    }

    private boolean split() { return bottom.getVisibility() != GONE; }

    private int handleHeight() { return split() ? handle.getLayoutParams().height : 0; }

    /** Height of the bottom pane for a total height of h (handle included). */
    private int bottomHeight(int h) {
        if (!split()) return 0;
        int avail = Math.max(0, h - handleHeight());
        int min = minPart();
        if (collapsed) return avail < 2 * min ? avail / 2 : avail - min;
        if (avail < 2 * min) return avail / 2;
        return Math.max(min, Math.min(avail - min, Math.round(avail * bottomFraction)));
    }

    @Override
    protected void onMeasure(int wSpec, int hSpec) {
        int w = resolveSize(getSuggestedMinimumWidth(), wSpec);
        int h = resolveSize(getSuggestedMinimumHeight(), hSpec);
        setMeasuredDimension(w, h);

        int hh = handleHeight();
        int bh = bottomHeight(h);
        int th = Math.max(0, h - hh - bh);
        int exactW = MeasureSpec.makeMeasureSpec(w, MeasureSpec.EXACTLY);
        top.measure(exactW, MeasureSpec.makeMeasureSpec(th, MeasureSpec.EXACTLY));
        handle.measure(exactW, MeasureSpec.makeMeasureSpec(hh, MeasureSpec.EXACTLY));
        bottom.measure(exactW, MeasureSpec.makeMeasureSpec(bh, MeasureSpec.EXACTLY));
    }

    @Override
    protected void onLayout(boolean changed, int l, int t, int r, int b) {
        int w = r - l, h = b - t;
        int hh = handleHeight();
        int bh = bottomHeight(h);
        int th = Math.max(0, h - hh - bh);
        top.layout(0, 0, w, th);
        handle.layout(0, th, w, th + hh);
        bottom.layout(0, th + hh, w, th + hh + bh);
    }

    private boolean onHandleTouch(MotionEvent e) {
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                if (collapsed) return true;
                grabOffset = e.getY();
                getParent().requestDisallowInterceptTouchEvent(true);
                if (listener != null) listener.onDragging(true);
                return true;
            case MotionEvent.ACTION_MOVE: {
                if (collapsed) return true;
                // top edge of the handle that keeps the finger where it grabbed it, in this layout's coordinates
                float handleTop = e.getRawY() - rawTop() - grabOffset;
                int avail = Math.max(1, getHeight() - handleHeight());
                float topHeight = Math.max(0f, Math.min(avail, handleTop));
                setBottomFraction(1f - topHeight / avail);
                return true;
            }
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_CANCEL:
                if (!collapsed && listener != null) {
                    listener.onDragging(false);
                    listener.onFractionChanged(bottomFraction);
                }
                return true;
            default:
                return true;
        }
    }

    private float rawTop() {
        int[] loc = new int[2];
        getLocationOnScreen(loc);
        return loc[1];
    }
}
