package git.artdeell.mojo.awt;

import java.awt.Canvas;
import java.awt.Component;
import java.awt.Container;
import java.awt.EventQueue;
import java.awt.Frame;
import java.awt.Insets;
import java.lang.reflect.InvocationTargetException;

/** Legacy applet clients return from main after launching an independent render thread. */
public final class LegacyGame {
    private LegacyGame() {}

    public static void await(int surfaceWidth, int surfaceHeight)
            throws InterruptedException, InvocationTargetException {
        Thread thread = Thread.getAllStackTraces().keySet().stream()
                .filter(t -> t != Thread.currentThread() && t.isAlive()
                        && !t.isDaemon() && "Minecraft main thread".equals(t.getName()))
                .findFirst().orElse(null);
        if (thread == null) return;

        // The AWT frame is virtual on Android. Keep its Canvas aligned with the
        // real GLFW surface rather than using the desktop applet's startup size.
        EventQueue.invokeAndWait(() -> {
            for (Frame frame : Frame.getFrames()) {
                if (!frame.isDisplayable() || !hasCanvas(frame)) continue;
                Insets insets = frame.getInsets();
                frame.setSize(surfaceWidth + insets.left + insets.right,
                        surfaceHeight + insets.top + insets.bottom);
                frame.validate();
            }
        });
        thread.join();
    }

    private static boolean hasCanvas(Container container) {
        for (Component component : container.getComponents()) {
            if (component instanceof Canvas) return true;
            if (component instanceof Container && hasCanvas((Container) component)) return true;
        }
        return false;
    }
}
