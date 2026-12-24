package dev.bricked.ev3.drive

import dev.bricked.ev3.link.Link
import dev.bricked.ev3.link.LinkException
import java.nio.ByteBuffer
import java.util.concurrent.TimeUnit
import java.util.concurrent.locks.ReentrantLock
import kotlin.concurrent.thread
import kotlin.concurrent.withLock
import kotlin.math.abs
import kotlinx.coroutines.delay

data class MotorValue(val connected: Boolean, val stalled: Boolean, val position: Int, val speed: Int)

/**
 * Sends the state of the motors as fast as the connection takes it. At most two frames are on the way, the next one always has
 * the newest state, so no queue can grow and make the vehicle late.
 */
class Driver(private val link: Link, val mixer: Mixer, private val onPriority: () -> Unit = {}, private val onEnd: (String?) -> Unit = {}) {
    /** Milliseconds from sending a state to its confirmation. It grows also while the brick is silent. */
    val latency: Float get() = lock.withLock { maxOf(average, silence() / 1e6f) }
    private var average = 0f
    @Volatile var motors: List<MotorValue> = emptyList()
        private set
    @Volatile var ready = false
        private set

    private val lock = ReentrantLock()
    private val wake = lock.newCondition()
    private var changed = true
    private var stopped = false
    private var sent = 0
    private var confirmed = 0
    private val times = LongArray(256)
    private lateinit var worker: Thread

    /** before: the one that this one replaces, the brick allows only one */
    fun start(before: Driver? = null): Driver {
        worker = thread(name = "ev3-drive", priority = Thread.MAX_PRIORITY) {
            before?.stop()
            before?.worker?.join(2000)
            onPriority()
            var why: String? = null
            try {
                loop()
            } catch (e: LinkException) {
                why = e.message
            }
            ready = false
            val reason = if (lock.withLock { stopped }) null else why
            onEnd(reason)
        }
        return this
    }

    fun set(source: String, value: Float) {
        if (mixer.set(source, value)) touch()
    }

    fun touch() = lock.withLock {
        changed = true
        wake.signal()
    }

    fun stop() = lock.withLock {
        stopped = true
        wake.signal()
    }

    // How long the oldest state on the way waits
    private fun silence() = if (ready && sent != confirmed) System.nanoTime() - times[(confirmed + 1) and 255] else 0

    private fun loop() {
        val s = link.open("drive", TIMEOUT.toString(), *(if (mixer.vehicle.together) arrayOf("together") else emptyArray())) { received(it) }
        var last = 0L
        var moving = false
        while (true) {
            lock.withLock {
                while (!stopped) {
                    // the brick has refused or ended it
                    if (s.error != null) break
                    if (silence() > LOST) { // the session connects again
                        link.close()
                        throw LinkException("the brick does not answer")
                    }
                    val now = System.nanoTime()
                    val since = now - last
                    val wait = when {
                        !ready || sent - confirmed >= WINDOW -> 100_000_000L
                        changed || moving -> SHORTEST - since
                        else -> KEEP - since
                    }
                    if (ready && sent - confirmed < WINDOW && wait <= 0) break
                    wake.await(wait.coerceAtLeast(100_000L), TimeUnit.NANOSECONDS)
                }
                changed = false
            }
            s.error?.let { throw LinkException(it) }
            if (lock.withLock { stopped }) {
                if (!link.closed) s.end()
                return
            }
            last = System.nanoTime()
            val (targets, more) = mixer.step(last)
            moving = more
            val number = lock.withLock { (++sent).also { times[it and 255] = last } }
            s.send(Mixer.frame(number, targets))
        }
    }

    // From the thread that reads the connection
    private fun received(data: ByteArray) {
        val now = System.nanoTime()
        lock.withLock {
            if (!ready) {
                ready = true
            } else if (data.size >= 2) {
                val number = (data[0].toInt() and 255 shl 8) or (data[1].toInt() and 255)
                confirmed = sent - ((sent - number) and 0xFFFF)
                val ms = (now - times[number and 255]) / 1e6f
                average = if (average == 0f) ms else average * 0.9f + ms * 0.1f
            }
            wake.signal()
        }
        if (data.size == 30) {
            val b = ByteBuffer.wrap(data, 2, 28)
            motors = List(4) {
                val flags = b.get().toInt()
                MotorValue(flags and 1 != 0, flags and 2 != 0, b.getInt(), b.getShort().toInt())
            }
        }
    }

    /** Turns a steering to both ends and makes the middle its zero. */
    suspend fun findMiddle(motor: Int): Boolean {
        try {
            val a = end(motor, 350) ?: return false
            val b = end(motor, -350) ?: return false
            if (abs(a - b) < 10) return false
            mixer.override[motor] = Target(Target.COAST)
            touch()
            delay(300)
            val here = motors.getOrNull(motor)?.position ?: return false
            link.request("zero", ('A' + motor).toString(), (here - (a + b) / 2).toString())
            return true
        } finally {
            mixer.override.remove(motor)
            touch()
        }
    }

    private suspend fun end(motor: Int, power: Int): Int? {
        mixer.override[motor] = Target(Target.POWER, power)
        touch()
        delay(350)
        var before = Int.MAX_VALUE
        repeat(20) {
            val m = motors.getOrNull(motor)?.takeIf { it.connected } ?: return null
            if (before != Int.MAX_VALUE && abs(m.position - before) < 3) return m.position
            before = m.position
            delay(250)
        }
        return null // it turns round and round
    }

    private companion object {
        const val TIMEOUT = 500
        const val WINDOW = 2
        const val SHORTEST = 5_000_000L
        const val KEEP = 100_000_000L
        const val LOST = 4_000_000_000L
    }
}
