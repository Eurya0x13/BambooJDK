public final class LauncherExitCheck {
    public static void main(String[] args) {
        throw new IllegalStateException("expected launcher test failure");
    }
}
