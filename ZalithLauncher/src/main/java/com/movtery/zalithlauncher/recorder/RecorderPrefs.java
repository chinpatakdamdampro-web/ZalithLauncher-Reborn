package com.movtery.zalithlauncher.recorder;

import android.content.Context;
import android.content.SharedPreferences;
import android.media.MediaFormat;

/**
 * Lightweight SharedPreferences-backed config for the built-in recorder, kept
 * self-contained so it doesn't touch the launcher's settings framework.
 *
 * <p>Defaults (per spec): 720p / 60 FPS / 8 Mbps / hardware HEVC. Configurable
 * from 144p to 1080p and 15-120 FPS.</p>
 */
public final class RecorderPrefs {

    private static final String PREFS = "recordzy_recorder";

    private static final String KEY_ENABLED = "enabled";          // tee/recording support
    private static final String KEY_HEIGHT = "height";            // target output height
    private static final String KEY_FPS = "fps";
    private static final String KEY_BITRATE_KBPS = "bitrate_kbps";
    private static final String KEY_CODEC = "codec";              // "hevc" | "avc"
    private static final String KEY_RECORD_AUDIO = "record_audio";
    private static final String KEY_RECORD_GAME_AUDIO = "record_game_audio";
    private static final String KEY_VOICECHAT_BUTTON = "voicechat_button"; // push-to-talk button

    public static final int MIN_HEIGHT = 144;
    public static final int MAX_HEIGHT = 1080;
    public static final int MIN_FPS = 15;
    public static final int MAX_FPS = 120;

    private final SharedPreferences prefs;

    public RecorderPrefs(Context context) {
        this.prefs = context.getApplicationContext().getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    /** Whether the GPU capture tee is active. Default ON so recording can start
     *  instantly from the menu without relaunching the game. */
    public boolean isEnabled() {
        return prefs.getBoolean(KEY_ENABLED, true);
    }

    public void setEnabled(boolean v) {
        prefs.edit().putBoolean(KEY_ENABLED, v).apply();
    }

    /** Target output height. Default 720p; configurable 144p-1080p. */
    public int getHeight() {
        int h = prefs.getInt(KEY_HEIGHT, 720);
        return Math.max(MIN_HEIGHT, Math.min(h, MAX_HEIGHT));
    }

    public void setHeight(int v) {
        prefs.edit().putInt(KEY_HEIGHT, Math.max(MIN_HEIGHT, Math.min(v, MAX_HEIGHT))).apply();
    }

    /** Target FPS. Default 60; configurable 15-120. */
    public int getFps() {
        int fps = prefs.getInt(KEY_FPS, 60);
        return Math.max(MIN_FPS, Math.min(fps, MAX_FPS));
    }

    public void setFps(int v) {
        prefs.edit().putInt(KEY_FPS, Math.max(MIN_FPS, Math.min(v, MAX_FPS))).apply();
    }

    public int getBitrateKbps() {
        return Math.max(500, prefs.getInt(KEY_BITRATE_KBPS, 8000));
    }

    public void setBitrateKbps(int v) {
        prefs.edit().putInt(KEY_BITRATE_KBPS, v).apply();
    }

    private static final String KEY_AUDIO_DELAY_MS = "audio_delay_ms";

    /** Audio delay (A/V sync) in ms. 0 = AUTO (use the measured audio output
     *  latency). A positive value overrides with a fixed delay. Range 0-500. */
    public int getAudioDelayMs() {
        return Math.max(0, Math.min(500, prefs.getInt(KEY_AUDIO_DELAY_MS, 0)));
    }

    public void setAudioDelayMs(int v) {
        prefs.edit().putInt(KEY_AUDIO_DELAY_MS, Math.max(0, Math.min(500, v))).apply();
    }

    private static final String KEY_MIC_VOLUME_PCT = "mic_volume_pct";

    /** Push-to-talk mic volume, as a percentage of unity. 100 = same weight as
     *  the game audio; higher makes the voice louder than the game. Range 0-400. */
    public int getMicVolumePercent() {
        return Math.max(0, Math.min(400, prefs.getInt(KEY_MIC_VOLUME_PCT, 100)));
    }

    public void setMicVolumePercent(int v) {
        prefs.edit().putInt(KEY_MIC_VOLUME_PCT, Math.max(0, Math.min(400, v))).apply();
    }

    /** FFmpeg-free: returns the MediaCodec mime type. */
    public String getMimeType() {
        String codec = prefs.getString(KEY_CODEC, "hevc");
        return "avc".equalsIgnoreCase(codec)
                ? MediaFormat.MIMETYPE_VIDEO_AVC
                : MediaFormat.MIMETYPE_VIDEO_HEVC;
    }

    public void setCodec(String codec) {
        prefs.edit().putString(KEY_CODEC, codec).apply();
    }

    public boolean isRecordAudio() {
        return prefs.getBoolean(KEY_RECORD_AUDIO, true);
    }

    public void setRecordAudio(boolean v) {
        prefs.edit().putBoolean(KEY_RECORD_AUDIO, v).apply();
    }

    /** Capture the game's own audio output (via AudioPlaybackCapture). */
    public boolean isRecordGameAudio() {
        return prefs.getBoolean(KEY_RECORD_GAME_AUDIO, true);
    }

    public void setRecordGameAudio(boolean v) {
        prefs.edit().putBoolean(KEY_RECORD_GAME_AUDIO, v).apply();
    }

    /** Sound source for recordings: game audio with mic (push-to-talk), game audio only, or mic only. */
    public static final int AUDIO_BOTH = 0;
    public static final int AUDIO_GAME_ONLY = 1;
    public static final int AUDIO_MIC_ONLY = 2;

    private static final String KEY_AUDIO_SOURCE = "audio_source";

    public int getAudioSource() {
        int v = prefs.getInt(KEY_AUDIO_SOURCE, AUDIO_BOTH);
        return (v >= AUDIO_BOTH && v <= AUDIO_MIC_ONLY) ? v : AUDIO_BOTH;
    }

    public void setAudioSource(int v) {
        prefs.edit().putInt(KEY_AUDIO_SOURCE,
                Math.max(AUDIO_BOTH, Math.min(AUDIO_MIC_ONLY, v))).apply();
    }

    /** Whether to show the Voicechat push-to-talk button. */
    public boolean isVoicechatButton() {
        return prefs.getBoolean(KEY_VOICECHAT_BUTTON, true);
    }

    public void setVoicechatButton(boolean v) {
        prefs.edit().putBoolean(KEY_VOICECHAT_BUTTON, v).apply();
    }
}
