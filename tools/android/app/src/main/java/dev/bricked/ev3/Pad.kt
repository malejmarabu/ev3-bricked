package dev.bricked.ev3

import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent

/** A gamepad, connected to the phone by a cable or Bluetooth */
object Pad {
    interface Listener {
        fun axes(values: Map<String, Float>)
        fun button(name: String, down: Boolean)
    }

    @Volatile var listener: Listener? = null
    private val buttons = mapOf(
        KeyEvent.KEYCODE_BUTTON_A to "a", KeyEvent.KEYCODE_BUTTON_B to "b", KeyEvent.KEYCODE_BUTTON_X to "x", KeyEvent.KEYCODE_BUTTON_Y to "y",
        KeyEvent.KEYCODE_BUTTON_L1 to "l1", KeyEvent.KEYCODE_BUTTON_R1 to "r1", KeyEvent.KEYCODE_BUTTON_THUMBL to "l3", KeyEvent.KEYCODE_BUTTON_THUMBR to "r3",
        KeyEvent.KEYCODE_BUTTON_START to "start", KeyEvent.KEYCODE_BUTTON_SELECT to "select", KeyEvent.KEYCODE_DPAD_UP to "up", KeyEvent.KEYCODE_DPAD_DOWN to "down",
        KeyEvent.KEYCODE_DPAD_LEFT to "west", KeyEvent.KEYCODE_DPAD_RIGHT to "east")
    val buttonNames = listOf("a", "b", "x", "y", "l1", "r1", "l3", "r3", "start", "select", "up", "down", "west", "east")

    fun motion(e: MotionEvent): Boolean {
        val to = listener ?: return false
        if (!e.isFromSource(InputDevice.SOURCE_JOYSTICK) || e.action != MotionEvent.ACTION_MOVE) return false
        fun v(axis: Int) = e.getAxisValue(axis)
        // makers do not agree which axes the triggers and the right stick have
        val right = e.device?.getMotionRange(MotionEvent.AXIS_RX, e.source) != null && e.device?.getMotionRange(MotionEvent.AXIS_Z, e.source) == null
        to.axes(mapOf("lx" to v(MotionEvent.AXIS_X), "ly" to -v(MotionEvent.AXIS_Y),
            "rx" to v(if (right) MotionEvent.AXIS_RX else MotionEvent.AXIS_Z), "ry" to -v(if (right) MotionEvent.AXIS_RY else MotionEvent.AXIS_RZ),
            "hx" to v(MotionEvent.AXIS_HAT_X), "hy" to -v(MotionEvent.AXIS_HAT_Y),
            "lt" to maxOf(v(MotionEvent.AXIS_LTRIGGER), v(MotionEvent.AXIS_BRAKE)), "rt" to maxOf(v(MotionEvent.AXIS_RTRIGGER), v(MotionEvent.AXIS_GAS))))
        return true
    }

    fun key(e: KeyEvent): Boolean {
        val to = listener ?: return false
        if (!e.isFromSource(InputDevice.SOURCE_GAMEPAD) && !e.isFromSource(InputDevice.SOURCE_JOYSTICK)) return false
        val name = buttons[e.keyCode] ?: return false
        if (e.repeatCount == 0) to.button(name, e.action == KeyEvent.ACTION_DOWN)
        return true
    }
}
