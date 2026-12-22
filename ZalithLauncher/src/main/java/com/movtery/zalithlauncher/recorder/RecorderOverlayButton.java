package com.movtery.zalithlauncher.recorder;

import android.annotation.SuppressLint;
import android.app.Activity;
import android.content.Context;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.TextView;

import com.movtery.zalithlauncher.R;

/**
 * Small floating "stop recording" button shown over the game ONLY while a
 * recording is running.
 *
 * <p>Drag it to move it to the side. Tap it to stop the recording. A drag and a
 * tap never mix: the button only counts as dragged after the finger moves past
 * the system touch slop, and a drag never triggers the stop action.</p>
 *
 * <p>The position is remembered as a fraction of the free space, so it stays in
 * a sensible place after the screen rotates or resizes.</p>
 */
public final class RecorderOverlayButton extends TextView {

    private static final String PREFS = "recordzy_overlay";
    private static final String KEY_X = "x_frac";
    private static final String KEY_Y = "y_frac";
    private static final float DEFAULT_X = 0.94f;
    private static final float DEFAULT_Y = 0.45f;

    private final FrameLayout parent;
    private final SharedPreferences prefs;
    private final Runnable stateListener;
    private final int touchSlop;

    private float downRawX;
    private float downRawY;
    private float startX;
    private float startY;
    private boolean dragging;

    public RecorderOverlayButton(Activity activity, FrameLayout parent) {
        super(activity);
        this.parent = parent;
        this.prefs = activity.getApplicationContext()
                .getSharedPreferences(PREFS, Context.MODE_PRIVATE);
        this.touchSlop = ViewConfiguration.get(activity).getScaledTouchSlop();

        int size = dp(56);
        setText("\u25A0");
        setTextColor(Color.WHITE);
        setTextSize(22);
        setGravity(Gravity.CENTER);
        setBackgroundResource(R.drawable.recorder_stop_button);
        setElevation(dp(6));
        setContentDescription("Stop recording");
        setClickable(true);
        setFocusable(true);
        setVisibility(GONE);

        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
                size, size, Gravity.TOP | Gravity.START);
        parent.addView(this, lp);

        stateListener = this::refreshVisibility;
        GameRecorder.getInstance().addStateListener(stateListener);
        parent.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {
            if (parent.getWidth() != (r - l) || parent.getHeight() != (b - t)) {
                if (getVisibility() == VISIBLE) {
                    placeFromPrefs();
                }
            }
        });
        refreshVisibility();
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    private void refreshVisibility() {
        boolean recording = GameRecorder.getInstance().isRecording();
        if (recording) {
            if (getVisibility() != VISIBLE) {
                setVisibility(VISIBLE);
                placeFromPrefs();
            }
        } else if (getVisibility() != GONE) {
            setVisibility(GONE);
        }
    }

    private int maxX() {
        return Math.max(0, parent.getWidth() - getWidth());
    }

    private int maxY() {
        return Math.max(0, parent.getHeight() - getHeight());
    }

    private void placeFromPrefs() {
        int mx = maxX();
        int my = maxY();
        if (mx <= 0 && my <= 0) {
            post(this::placeFromPrefs);
            return;
        }
        float fx = Math.max(0f, Math.min(1f, prefs.getFloat(KEY_X, DEFAULT_X)));
        float fy = Math.max(0f, Math.min(1f, prefs.getFloat(KEY_Y, DEFAULT_Y)));
        setX(fx * mx);
        setY(fy * my);
    }

    private void savePosition() {
        int mx = maxX();
        int my = maxY();
        prefs.edit()
                .putFloat(KEY_X, mx > 0 ? Math.max(0f, Math.min(1f, getX() / mx)) : DEFAULT_X)
                .putFloat(KEY_Y, my > 0 ? Math.max(0f, Math.min(1f, getY() / my)) : DEFAULT_Y)
                .apply();
    }

    @SuppressLint("ClickableViewAccessibility")
    @Override
    public boolean onTouchEvent(MotionEvent event) {
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                downRawX = event.getRawX();
                downRawY = event.getRawY();
                startX = getX();
                startY = getY();
                dragging = false;
                setPressed(true);
                return true;

            case MotionEvent.ACTION_MOVE: {
                float dx = event.getRawX() - downRawX;
                float dy = event.getRawY() - downRawY;
                if (!dragging && Math.hypot(dx, dy) > touchSlop) {
                    dragging = true;
                }
                if (dragging) {
                    float nx = Math.max(0f, Math.min(maxX(), startX + dx));
                    float ny = Math.max(0f, Math.min(maxY(), startY + dy));
                    setX(nx);
                    setY(ny);
                }
                return true;
            }

            case MotionEvent.ACTION_UP:
                setPressed(false);
                if (dragging) {
                    dragging = false;
                    savePosition();
                } else {
                    performClick();
                }
                return true;

            case MotionEvent.ACTION_CANCEL:
                setPressed(false);
                if (dragging) {
                    dragging = false;
                    savePosition();
                }
                return true;

            default:
                return super.onTouchEvent(event);
        }
    }

    @Override
    public boolean performClick() {
        GameRecorder.getInstance().stopRecording();
        return super.performClick();
    }

    /** Detach from the recorder. Call when the activity is destroyed. */
    public void release() {
        GameRecorder.getInstance().removeStateListener(stateListener);
        if (getParent() instanceof ViewGroup) {
            ((ViewGroup) getParent()).removeView(this);
        }
    }
}
