package dev.bricked;

/** Threads that do not keep the program running. */
final class Background {
    private Background() {}

    /** Runs the work again and again. An error in a callback of the program does not end it. */
    static void repeat(Runnable work) {
        Thread thread = new Thread(() -> {
            while (true) {
                try {
                    work.run();
                } catch (RuntimeException e) {
                    e.printStackTrace();
                }
            }
        }, "events");
        thread.setDaemon(true);
        thread.start();
    }
}
