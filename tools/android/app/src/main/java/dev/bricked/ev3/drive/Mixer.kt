package dev.bricked.ev3.drive

import java.nio.ByteBuffer
import java.util.concurrent.ConcurrentHashMap
import kotlin.math.abs
import kotlin.math.hypot
import kotlin.math.pow
import kotlin.math.roundToInt
import kotlin.math.sign

/** Without the middle, finer around it: 0 to 1 */
private fun shaped(value: Float, dead: Float, curve: Float): Float = if (value <= dead) 0f else ((value.coerceAtMost(1f) - dead) / (1 - dead)).pow(1 + 2 * curve)

fun shape(value: Float, dead: Float, curve: Float): Float = sign(value) * shaped(abs(value), dead, curve)

/** The same for both axes, so that the direction does not change. */
fun shape(x: Float, y: Float, dead: Float, curve: Float): Pair<Float, Float> {
    val length = hypot(x, y)
    if (length <= dead || length == 0f) return 0f to 0f
    val k = shaped(length, dead, curve) / length
    return x * k to y * k
}

/** The speed after some time on the way to another one: first slower, down to zero for the other direction, then faster */
fun ramped(from: Float, to: Float, ms: Float, up: Int, down: Int): Float {
    var v = from
    var left = ms
    if (v != 0f && (to * v < 0 || abs(to) < abs(v))) {
        val goal = if (to * v < 0) 0f else to
        val need = abs(goal - v) * down
        if (left < need) return v + sign(goal - v) * left / down
        left -= need
        v = goal
    }
    return if (abs(to - v) * up <= left) to else v + sign(to - v) * left / up
}

/** What one motor shall do, like in class Drive of ev3link */
data class Target(val mode: Int, val value: Int = 0, val extra: Int = 0) {
    companion object {
        const val COAST = 0
        const val BRAKE = 1
        const val HOLD = 2
        const val POWER = 3
        const val SPEED = 4
        const val POSITION = 5
        const val FREE = 255
    }
}

/** Counts from the positions of the controls what the motors do. */
class Mixer(@Volatile var vehicle: Vehicle) {
    private val axes = ConcurrentHashMap<String, Float>()
    private val now = FloatArray(4)
    private var last = 0L

    /** Angles that the motors have got. A finger on the glass always shakes a little, a steering must not repeat it. */
    private val held = arrayOfNulls<Int>(4)
    private var ramping = false
    @Volatile private var cut = false

    /** Motors with an angle that do not go to it before one of their controls moves */
    private val resting: MutableSet<Int> = ConcurrentHashMap.newKeySet()

    /** Instead of the controls, e.g. while the middle of a steering is searched */
    val override = ConcurrentHashMap<Int, Target>()

    init {
        // a limiter that nobody has touched does not limit
        for (c in vehicle.controls) if (c.limiter) axes["${c.id}.v"] = 1f
        // an arm stays where it is until somebody touches its slider
        val staying = vehicle.controls.filter { it.kind == Kind.SLIDER && !it.spring }.map { "${it.id}.v" }
        vehicle.motors.forEachIndexed { i, m -> if (m.inputs.any { it.source in staying }) resting += i }
    }

    /** True when something has changed */
    fun set(source: String, value: Float): Boolean {
        if (axes.put(source, value) == value) return false
        if (resting.isNotEmpty()) vehicle.motors.forEachIndexed { i, m -> if (m.inputs.any { it.source == source }) resting -= i }
        return true
    }

    fun get(source: String): Float = axes[source] ?: 0f

    fun release() {
        for (c in vehicle.controls) if (!c.limiter) for (a in c.kind.axes) axes["${c.id}.$a"] = 0f
    }

    /** Stops now, also motors that are set to slow down gently */
    fun halt() {
        resting += 0..3 // first, a state may be sent at any time
        cut = true
        release()
        override.clear()
    }

    private fun limit() = vehicle.controls.filter { it.limiter }.fold(1f) { l, c -> l * get("${c.id}.v").coerceIn(0f, 1f) }

    /** The targets for this moment and whether a slow start goes on */
    fun step(nanos: Long): Pair<List<Target>, Boolean> {
        // the time without any change does not belong to the start
        val ms = if (last == 0L) 0f else ((nanos - last) / 1e6f).coerceIn(0f, if (ramping) 100f else 5f)
        last = nanos
        if (cut) {
            cut = false
            now.fill(0f)
        }
        val limit = limit()
        var moving = false
        val targets = vehicle.motors.mapIndexed { i, m ->
            override[i]?.let { return@mapIndexed it }
            if (m.inputs.isEmpty()) return@mapIndexed Target(Target.FREE)
            var want = m.inputs.fold(0f) { sum, input -> sum + input.gain * get(input.source) }.coerceIn(-1f, 1f)
            if (m.invert) want = -want
            if (m.mode == Mode.POSITION && i in resting) {
                held[i] = null
                return@mapIndexed Target(Target.BRAKE)
            }
            if (m.mode == Mode.POSITION) {
                val angle = (want * m.range).roundToInt()
                // the middle and both ends are exact
                val calm = if (want == 0f || abs(want) == 1f) angle else held[i]?.coerceIn(angle - 1, angle + 1) ?: angle
                held[i] = calm
                return@mapIndexed Target(Target.POSITION, calm, (m.limit * 100).roundToInt())
            }
            want *= m.limit * limit
            now[i] = ramped(now[i], want, ms, m.ramp, m.down)
            if (now[i] != want) moving = true
            val value = (now[i] * 1000).roundToInt()
            when {
                abs(value) < 10 && want == 0f -> Target(m.halt.ordinal)
                m.mode == Mode.POWER -> Target(Target.POWER, value)
                else -> Target(Target.SPEED, value, 5) // the driver smooths the steps
            }
        }
        ramping = moving
        return targets to moving
    }

    companion object {
        fun frame(number: Int, targets: List<Target>): ByteArray = ByteBuffer.allocate(18).putShort(number.toShort()).apply {
            for (t in targets) put(t.mode.toByte()).putShort(t.value.toShort()).put(t.extra.toByte())
        }.array()
    }
}
