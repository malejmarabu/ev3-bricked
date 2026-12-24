package dev.bricked.ev3

import dev.bricked.ev3.drive.Act
import dev.bricked.ev3.drive.Action
import dev.bricked.ev3.link.DeniedException
import dev.bricked.ev3.link.Found
import dev.bricked.ev3.link.Link
import dev.bricked.ev3.link.LinkException
import dev.bricked.ev3.link.Stream
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.catch
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.json.JSONObject

/** A motor or a sensor */
data class Device(val port: String, val name: String, val detail: String, val values: List<String>, val value: Float, val units: String)

data class BrickState(val program: String, val percent: Int, val volts: Float, val motors: List<Device>, val sensors: List<Device>) {
    companion object {
        fun of(text: String): BrickState {
            val o = JSONObject(text)
            val motors = o.getJSONArray("motors")
            val sensors = o.getJSONArray("sensors")
            fun number(v: Double) = if (v == Math.rint(v)) v.toLong().toString() else "%.2f".format(v)
            return BrickState(o.getString("program"), o.getJSONObject("battery").getInt("percent"), o.getJSONObject("battery").getInt("mv") / 1000f,
                (0 until motors.length()).map { motors.getJSONObject(it) }.filter { it.has("name") }.map {
                    Device(it.getString("port"), it.getString("name"), "", listOf(it.getInt("position").toString(), it.getInt("speed").toString()), it.getInt("position").toFloat(), "")
                },
                (0 until sensors.length()).map { sensors.getJSONObject(it) }.filter { it.has("name") }.map {
                    val v = it.getJSONArray("values")
                    val all = (0 until v.length()).map(v::getDouble)
                    Device(it.getString("port"), it.getString("name"), it.getString("mode"), all.map(::number), all.firstOrNull()?.toFloat() ?: 0f, it.getString("units").replace("pct", "%"))
                })
        }
    }
}

/** A program that was started here, with its output */
class Run(val name: String) {
    val output = MutableStateFlow("")
    val code = MutableStateFlow<Int?>(null)
    internal var stream: Stream? = null

    internal fun add(text: String) {
        output.value = (output.value + text).takeLast(60_000)
    }
}

/** The connection to one brick. It comes back by itself when it is lost. */
class Session(private val app: App) {
    sealed interface State {
        data class Off(val problem: String? = null) : State
        data class Connecting(val name: String, val again: Boolean) : State
        data class On(val link: Link, val found: Found) : State
    }

    val state = MutableStateFlow<State>(State.Off())
    val brick = MutableStateFlow<BrickState?>(null)
    val run = MutableStateFlow<Run?>(null)

    /** Short messages for the user */
    val messages = MutableSharedFlow<String>(extraBufferCapacity = 8)

    val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private var job: Job? = null
    private var sleep: Job? = null
    private var paused: Found? = null

    val link: Link? get() = (state.value as? State.On)?.link

    fun connect(to: Found) {
        val before = link
        job?.cancel()
        paused = null
        job = scope.launch {
            before?.let { withContext(Dispatchers.IO) { it.close() } }
            open(to, false)
        }
    }

    private suspend fun open(to: Found, again: Boolean) {
        state.value = State.Connecting(to.name, again)
        val opened = try {
            app.finder.connect(to.address)
        } catch (e: LinkException) {
            if (again && e !is DeniedException) throw e
            state.value = State.Off(if (e is DeniedException) app.getString(R.string.denied, e.brick) else app.getString(R.string.cannot_connect, to.name) + detail(e))
            return
        }
        val found = to.copy(name = opened.name, paired = true)
        if (job?.isActive != true) {
            withContext(Dispatchers.IO) { opened.close() }
            return
        }
        app.bricks.last = found
        state.value = State.On(opened, found)
        opened.onClose = { scope.launch { lost(opened, found) } }
        if (opened.closed) return lost(opened, found)
        scope.launch {
            // the brick has no battery for its clock
            runCatching { opened.request("time", (System.currentTimeMillis() / 1000).toString()) }
            opened.follow("watch", "250").catch { }.collect { data -> runCatching { BrickState.of(data.decodeToString()) }.onSuccess { if (link === opened) brick.value = it } }
        }
    }

    private fun lost(gone: Link, found: Found) {
        if (link !== gone) return
        brick.value = null
        run.value?.let { if (it.code.value == null) it.stream = null }
        state.value = State.Connecting(found.name, true)
        job = scope.launch {
            repeat(60) {
                try {
                    return@launch open(found, true)
                } catch (_: LinkException) {
                    delay(1500)
                }
            }
            state.value = State.Off(app.getString(R.string.lost, found.name))
        }
    }

    fun disconnect(problem: String? = null) {
        val before = link
        job?.cancel()
        paused = null
        state.value = State.Off(problem)
        brick.value = null
        if (before != null) scope.launch(Dispatchers.IO) { before.close() }
    }

    /** The app is not visible: a minute later the brick is free for others. */
    fun background() {
        sleep?.cancel()
        sleep = scope.launch {
            delay(60_000)
            val on = state.value
            val found = (on as? State.On)?.found ?: if (on is State.Connecting) app.bricks.last else null
            disconnect()
            paused = found
        }
    }

    fun foreground() {
        sleep?.cancel()
        paused?.let(::connect)
    }

    private fun detail(e: Throwable) = e.message?.let { "\n$it" } ?: ""
    fun say(text: String) = messages.tryEmit(text)

    /** Does something with the brick and shows why it was not possible. */
    fun with(what: suspend (Link) -> Unit) {
        val to = link ?: return Unit.also { say(app.getString(R.string.not_connected)) }
        scope.launch {
            try {
                what(to)
            } catch (e: java.io.IOException) {
                say(e.message ?: e.toString())
            }
        }
    }

    // ---------------------------------------------------------------- programs

    fun start(path: String) = with { to ->
        val r = Run(path.substringAfterLast('/'))
        run.value = r
        val s = withContext(Dispatchers.IO) { to.open("run", path) }
        r.stream = s
        val decoder = Utf8()
        try {
            for (part in s.data) r.add(decoder.decode(part))
            r.code.value = s.result?.toIntOrNull() ?: 0
        } catch (e: java.io.IOException) {
            r.add("\n${e.message}\n")
            r.code.value = -1
        }
    }

    fun stop() = with { it.request("stop") }

    /** A line for the running program */
    fun send(text: String) {
        val s = run.value?.takeIf { it.code.value == null }?.stream ?: return Unit.also { say(app.getString(R.string.no_program)) }
        with { withContext(Dispatchers.IO) { s.send((text + "\n").toByteArray()) } }
    }

    fun act(a: Action) {
        val motor = ('A' + a.a.coerceIn(0, 3)).toString()
        when (a.act) {
            Act.RUN -> if (a.text.isNotEmpty()) start(a.text)
            Act.STOP -> if (brick.value?.program?.isNotEmpty() == true) stop()
            Act.TURN -> with { it.request("turn", motor, a.b.toString(), a.text.ifEmpty { "50" }) }
            Act.TONE -> with { it.request("tone", a.a.toString(), a.b.toString()) }
            Act.PLAY -> with { it.request("play", a.text) }
            Act.LED -> with { it.request("led", a.text.ifEmpty { "green" }) }
            Act.SEND -> send(a.text)
            Act.KEY -> with { it.request("key", a.text.ifEmpty { "enter" }) }
            Act.SHELL -> with { l -> l.shell(a.text).let { (code, text) -> if (code != 0) say(text.trim().take(200).ifEmpty { "$code" }) } }
            Act.ZERO -> with { it.request("zero", motor, "0") }
        }
    }
}

/** A letter can be cut between two parts. */
class Utf8 {
    private var rest = ByteArray(0)

    fun decode(part: ByteArray): String {
        val all = rest + part
        var end = all.size
        var i = end - 1
        while (i >= 0 && end - i <= 3 && all[i].toInt() and 0xC0 == 0x80) i--
        if (i >= 0) {
            val b = all[i].toInt() and 0xFF
            val length = when { b >= 0xF0 -> 4; b >= 0xE0 -> 3; b >= 0xC0 -> 2; else -> 1 }
            if (length > 1 && end - i < length) end = i
        }
        rest = all.copyOfRange(end, all.size)
        return all.decodeToString(0, end)
    }
}
