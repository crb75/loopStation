package com.loopstation

import android.Manifest
import android.content.pm.PackageManager
import android.os.Bundle
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import com.loopstation.ui.LoopStationApp

class MainActivity : ComponentActivity() {

    private val vm: LoopViewModel by viewModels()
    private var micGranted by mutableStateOf(false)

    private val askMic = registerForActivityResult(ActivityResultContracts.RequestPermission()) { ok ->
        micGranted = ok
        if (ok) vm.io.start()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        enableEdgeToEdge()
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        volumeControlStream = android.media.AudioManager.STREAM_MUSIC
        micGranted = checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED
        if (!micGranted) askMic.launch(Manifest.permission.RECORD_AUDIO)
        setContent {
            LoopStationApp(vm, micGranted, onAskMic = { askMic.launch(Manifest.permission.RECORD_AUDIO) })
        }
    }

    override fun onStart() {
        super.onStart()
        micGranted = checkSelfPermission(Manifest.permission.RECORD_AUDIO) == PackageManager.PERMISSION_GRANTED
        if (micGranted) vm.io.start()
    }

    override fun onStop() {
        super.onStop()
        // la rotation n'existe pas (portrait fixe) : on coupe l'audio dès que l'appli n'est plus visible
        vm.io.stop()
        vm.savePrefs()
    }
}
