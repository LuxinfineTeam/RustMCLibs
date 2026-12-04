package git.artdeell.mojo.awt;

import android.view.Surface;

/**
 * Java endpoint for the JNI symbols inherited from MojoLauncher. The package
 * name is part of that ABI. The launcher can supply its own Android callbacks
 * without bringing in MojoLauncher's Activity or UI.
 */
public final class AWTBridge {
    public interface Host {
        void onWindowOpened();
        void queryClipboard();
        void setClipboard(String text);
        void openLink(String link);
    }

    private static volatile Host host;

    private AWTBridge() {}

    /** Install on the Android VM before starting the game JVM. Null detaches it. */
    public static void setHost(Host newHost) {
        host = newHost;
    }

    public static void notifyWindowOpened() {
        Host current = host;
        if (current != null) current.onWindowOpened();
    }

    public static void queryClipboardString() {
        Host current = host;
        if (current != null) current.queryClipboard();
    }

    public static void putClipboardString(String text) {
        Host current = host;
        if (current != null) current.setClipboard(text);
    }

    public static void openLink(String link) {
        Host current = host;
        if (current != null) current.openLink(link);
    }

    public static native void nativeClipboardReceived(String data, String mimeTypeSub);
    public static native void nativeMoveWindow(int x, int y);
    public static native void nativeBeginRendering(Surface surface, int width, int height);
    public static native void nativeEndRendering();
    public static native void nativeSendCursorPos(int x, int y);
    public static native boolean nativeSendKeyEvent(int keycode, int state, int mods, int codepoint);
    public static native void nativeSendMouseEvent(int button, int state, int mods);
    public static native void nativeResize(int width, int height);
    public static native void nativeTypeChars(String chars);
}
