-keepattributes SourceFile,LineNumberTable

# Referenced from native code (FindClass / GetMethodID / RegisterNatives). The classes and members that
# carry @Keep are kept by that annotation; these are the ones that cannot.
-keep class com.termux.x11.LorieView {
    native <methods>;
    void resetIme();
}
-keep class com.termux.x11.LorieView$CriticalNativeProbe {
    native <methods>;
}
-keep class com.termux.x11.CmdEntryPoint { *; }
