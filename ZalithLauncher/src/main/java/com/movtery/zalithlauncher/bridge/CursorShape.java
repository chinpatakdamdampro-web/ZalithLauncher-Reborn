package com.movtery.zalithlauncher.bridge;

/**
 * Mouse pointer shapes reported by the game through GLFW.
 * Hotspot percentages match the default cursor textures used by Zalith Launcher 2.
 */
public enum CursorShape {
    Arrow(0, 0),
    IBeam(50, 50),
    Hand(23, 0),
    CrossHair(50, 50),
    ResizeNS(50, 50),
    ResizeEW(50, 50),
    ResizeAll(50, 50),
    NotAllowed(50, 50);

    public final int hotspotXPercent;
    public final int hotspotYPercent;

    CursorShape(int hotspotXPercent, int hotspotYPercent) {
        this.hotspotXPercent = hotspotXPercent;
        this.hotspotYPercent = hotspotYPercent;
    }
}
