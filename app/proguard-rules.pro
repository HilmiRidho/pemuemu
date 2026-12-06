# libtermux.so (JNI) looks up classes and methods of the terminal emulator by their original names: do not rename or remove them.
-keep class com.termux.terminal.** { *; }
-dontwarn com.termux.**
# the X server's JNI entry points are kept by the lorie module's own rules (x11/lorie/proguard-rules.pro)

# debug/verbose logging is not needed in release
-assumenosideeffects class android.util.Log {
    public static int v(...);
    public static int d(...);
}
-repackageclasses ''
-allowaccessmodification
