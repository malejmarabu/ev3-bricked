package dev.bricked.ev3

import android.annotation.SuppressLint
import android.os.Bundle
import android.view.KeyEvent
import android.view.MotionEvent
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import dev.bricked.ev3.ui.Main
import dev.bricked.ev3.ui.Theme

class MainActivity : ComponentActivity() {
    private val app get() = application as App

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        setContent { Theme { Main(app) } }
        if (savedInstanceState == null && app.session.state.value is Session.State.Off) app.bricks.last?.let { app.session.connect(it) }
    }

    override fun onStart() {
        super.onStart()
        app.session.foreground()
    }

    override fun onStop() {
        super.onStop()
        app.session.background()
    }

    override fun dispatchGenericMotionEvent(e: MotionEvent) = Pad.motion(e) || super.dispatchGenericMotionEvent(e)
    @SuppressLint("RestrictedApi") // a method of Activity, the check is wrong
    override fun dispatchKeyEvent(event: KeyEvent) = Pad.key(event) || super.dispatchKeyEvent(event)
}
