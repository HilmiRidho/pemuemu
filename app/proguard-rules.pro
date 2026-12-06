# libtermux.so (JNI) looks up classes and methods by their original names: do not rename or remove them.
-keep class com.termux.** { *; }
-dontwarn com.termux.**
