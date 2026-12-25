# Le pont JNI est appelé par son nom depuis libloopstation.so : ni renommage ni suppression.
-keep class com.loopstation.audio.NativeBridge { *; }
