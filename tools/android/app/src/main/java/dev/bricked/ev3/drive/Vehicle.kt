package dev.bricked.ev3.drive

import org.json.JSONArray
import org.json.JSONObject
import java.util.UUID

/** Controls on the screen. The axes are what they give to the motors. */
enum class Kind(val axes: List<String>) {
    JOYSTICK(listOf("x", "y")),
    DPAD(listOf("x", "y")),
    TILT(listOf("x", "y")),
    SLIDER(listOf("v")),
    WHEEL(listOf("v")),
    BUTTON(listOf("v")),
    VALUE(emptyList()),
    SCREEN(emptyList()),
}

/** What a button does besides turning motors */
enum class Act { RUN, STOP, TURN, TONE, PLAY, LED, SEND, KEY, SHELL, ZERO }

data class Action(val act: Act, val text: String = "", val a: Int = 0, val b: Int = 0) {
    fun json() = JSONObject().put("act", act.name).put("text", text).put("a", a).put("b", b)

    companion object {
        fun of(o: JSONObject): Action? = enum<Act>(o.optString("act"))?.let { Action(it, o.optString("text").take(500), o.optInt("a"), o.optInt("b")) }
    }
}

/** Position and size are parts of the screen from 0 to 1. */
data class Control(
    val id: String,
    val kind: Kind,
    val x: Float, val y: Float, val w: Float, val h: Float,
    val label: String = "",
    val color: Int = 0,
    val dead: Float = 0.06f,      // JOYSTICK, SLIDER, WHEEL, TILT: the middle that does nothing
    val curve: Float = 0.3f,      // finer around the middle
    val vertical: Boolean = true, // SLIDER
    val oneWay: Boolean = false,  // SLIDER: from 0 to 1, like a pedal
    val spring: Boolean = true,   // SLIDER, WHEEL: goes back when it is released
    val limiter: Boolean = false, // SLIDER: the most that all motors may do
    val toggle: Boolean = false,  // BUTTON: stays on
    val angle: Int = 90,          // WHEEL, TILT: degrees to the full value
    val source: String = "battery", // VALUE
    val pad: String = "",         // the same on a gamepad
    val actions: List<Action> = emptyList(),
) {
    fun json(): JSONObject = JSONObject().put("id", id).put("kind", kind.name).put("x", x).put("y", y).put("w", w).put("h", h)
        .put("label", label).put("color", color).put("dead", dead).put("curve", curve).put("vertical", vertical).put("oneWay", oneWay)
        .put("spring", spring).put("limiter", limiter).put("toggle", toggle).put("angle", angle).put("source", source).put("pad", pad)
        .put("actions", JSONArray(actions.map { it.json() }))

    companion object {
        fun of(o: JSONObject): Control? {
            val kind = enum<Kind>(o.optString("kind")) ?: return null
            val d = Control(o.getString("id").take(40), kind, 0f, 0f, 0.2f, 0.2f)
            val w = o.float("w", d.w).coerceIn(0.05f, 1f)
            val h = o.float("h", d.h).coerceIn(0.05f, 1f)
            return Control(d.id, kind, o.float("x", 0f).coerceIn(0f, 1 - w), o.float("y", 0f).coerceIn(0f, 1 - h), w, h,
                o.optString("label").take(60), o.optInt("color").coerceIn(0, 7), o.float("dead", d.dead).coerceIn(0f, 0.5f), o.float("curve", d.curve).coerceIn(0f, 1f),
                o.optBoolean("vertical", d.vertical), o.optBoolean("oneWay"), o.optBoolean("spring", true), o.optBoolean("limiter"), o.optBoolean("toggle"),
                o.optInt("angle", d.angle).coerceIn(10, 360), o.optString("source", d.source), o.optString("pad"),
                o.optJSONArray("actions").objects().mapNotNull(Action::of).take(10))
        }
    }
}

enum class Mode { POWER, SPEED, POSITION }
enum class Halt { COAST, BRAKE, HOLD }

/** One control that turns a motor. source is "<control>.<axis>", gain from -1 to 1. */
data class Input(val source: String, val gain: Float)

data class MotorSetup(
    val inputs: List<Input> = emptyList(),
    val mode: Mode = Mode.POWER,
    val invert: Boolean = false,
    val limit: Float = 1f,   // the fastest speed
    val ramp: Int = 0,       // POWER, SPEED: ms from zero to the full speed
    val down: Int = 0,       // the same from the full speed to zero
    val halt: Halt = Halt.BRAKE,
    val range: Int = 45,     // POSITION: degrees to each side
) {
    fun json(): JSONObject = JSONObject().put("mode", mode.name).put("invert", invert).put("limit", limit).put("ramp", ramp).put("down", down).put("halt", halt.name)
        .put("range", range).put("inputs", JSONArray(inputs.map { JSONObject().put("source", it.source).put("gain", it.gain) }))

    companion object {
        fun of(o: JSONObject?): MotorSetup {
            if (o == null) return MotorSetup()
            val ramp = o.optInt("ramp").coerceIn(0, 5000)
            return MotorSetup(o.optJSONArray("inputs").objects().map { Input(it.optString("source"), it.float("gain", 1f).coerceIn(-1f, 1f)) }.take(16),
                enum<Mode>(o.optString("mode")) ?: Mode.POWER, o.optBoolean("invert"), o.float("limit", 1f).coerceIn(0.05f, 1f), ramp, o.optInt("down", ramp).coerceIn(0, 5000),
                enum<Halt>(o.optString("halt")) ?: Halt.BRAKE, o.optInt("range", 45).coerceIn(5, 3000))
        }
    }
}

data class Vehicle(
    val id: String = UUID.randomUUID().toString(),
    val name: String,
    val controls: List<Control> = emptyList(),
    val motors: List<MotorSetup> = List(4) { MotorSetup() }, // A to D
    val together: Boolean = false, // drives also while a program runs
) {
    fun json(): JSONObject = JSONObject().put("ev3vehicle", 1).put("id", id).put("name", name).put("together", together)
        .put("controls", JSONArray(controls.map { it.json() })).put("motors", JSONArray(motors.map { it.json() }))

    fun replace(c: Control) = copy(controls = controls.map { if (it.id == c.id) c else it })
    fun without(id: String) = copy(controls = controls.filter { it.id != id }, motors = motors.map { m -> m.copy(inputs = m.inputs.filter { it.source.substringBeforeLast('.') != id }) })
    fun motor(i: Int, m: MotorSetup) = copy(motors = motors.mapIndexed { n, old -> if (n == i) m else old })

    companion object {
        /** From a file that may come from anybody. Commands for the shell are left out unless they are from this phone. */
        fun of(o: JSONObject, own: Boolean): Vehicle {
            require(o.optInt("ev3vehicle") == 1) { "this is not a vehicle" }
            val controls = o.optJSONArray("controls").objects().mapNotNull(Control::of).distinctBy { it.id }.take(60)
            val motors = o.optJSONArray("motors")
            return Vehicle(if (own) o.getString("id") else UUID.randomUUID().toString(), o.optString("name").ifBlank { "EV3" }.take(60),
                if (own) controls else controls.map { c -> c.copy(actions = c.actions.filter { it.act != Act.SHELL }) },
                List(4) { MotorSetup.of(motors?.optJSONObject(it)) }, o.optBoolean("together"))
        }
    }
}

private inline fun <reified T : Enum<T>> enum(name: String): T? = enumValues<T>().find { it.name == name }
private fun JSONObject.float(name: String, other: Float) = optDouble(name, other.toDouble()).toFloat().let { if (it.isFinite()) it else other }
private fun JSONArray?.objects(): List<JSONObject> = if (this == null) emptyList() else (0 until length()).mapNotNull { optJSONObject(it) }
