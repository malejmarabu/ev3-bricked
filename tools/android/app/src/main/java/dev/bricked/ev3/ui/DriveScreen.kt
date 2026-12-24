package dev.bricked.ev3.ui

import android.app.Activity
import android.content.Context
import android.content.pm.ActivityInfo
import android.hardware.Sensor
import android.hardware.SensorEvent
import android.hardware.SensorEventListener
import android.hardware.SensorManager
import android.net.wifi.WifiManager
import android.os.Build
import android.os.Process
import android.view.Surface
import androidx.activity.compose.BackHandler
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.rounded.Add
import androidx.compose.material.icons.rounded.Check
import androidx.compose.material.icons.rounded.Edit
import androidx.compose.material.icons.rounded.Settings
import androidx.compose.material.icons.rounded.Tune
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.activity.compose.LocalActivity
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.compose.LifecycleResumeEffect
import dev.bricked.ev3.App
import dev.bricked.ev3.Pad
import dev.bricked.ev3.R
import dev.bricked.ev3.Session
import dev.bricked.ev3.drive.Control
import dev.bricked.ev3.drive.Driver
import dev.bricked.ev3.drive.Kind
import dev.bricked.ev3.drive.Mixer
import dev.bricked.ev3.drive.Vehicle
import kotlin.math.asin
import kotlin.math.atan2
import kotlin.math.roundToInt
import kotlinx.coroutines.delay

private enum class Sheet { ADD, CONTROL, MOTORS, OPTIONS }

@Composable
fun DriveScreen(app: App, vehicle: Vehicle, edit: Boolean, snack: SnackbarHostState, back: () -> Unit) = Theme(true) {
    val session = app.session
    val activity = LocalActivity.current!!
    var editing by remember { mutableStateOf(edit) }
    var selected by remember { mutableStateOf<String?>(null) }
    var sheet by remember { mutableStateOf<Sheet?>(null) }
    var resumed by remember { mutableStateOf(false) }
    var attempt by remember { mutableIntStateOf(0) }
    var driver by remember { mutableStateOf<Driver?>(null) }
    var problem by remember { mutableStateOf<String?>(null) }
    var latency by remember { mutableFloatStateOf(0f) }
    val state by session.state.collectAsState()
    val brick by session.brick.collectAsState()
    val link = (state as? Session.State.On)?.link
    val program = brick?.program.orEmpty()
    val blocked = program.isNotEmpty() && !vehicle.together
    val now by rememberUpdatedState(vehicle)

    val view = remember {
        ControlsView(activity, object : ControlsView.Listener {
            override fun input(source: String, value: Float) { driver?.set(source, value) }
            override fun press(c: Control, down: Boolean) { if (down) c.actions.forEach(session::act) }
            override fun select(id: String?) { selected = id }
            override fun changed(c: Control) = app.garage.put(now.replace(c))
        })
    }
    view.vehicle = vehicle
    view.editing = editing
    view.selected = selected
    view.texts = { c -> value(app, c.source, driver) }
    view.picture = if (vehicle.controls.any { it.kind == Kind.SCREEN }) rememberScreen(link, if (editing) 150 else 300) else null

    BackHandler { if (editing) editing = false else back() }
    FullScreen(activity)
    LifecycleResumeEffect(Unit) {
        resumed = true
        onPauseOrDispose {
            resumed = false
            view.release()
        }
    }
    DisposableEffect(link, resumed, blocked, vehicle.together, attempt) {
        if (link != null && resumed && !blocked) {
            problem = null
            val mixer = Mixer(vehicle)
            driver = Driver(link, mixer, { Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_DISPLAY) }) { why -> if (why != null && !link.closed) problem = why }.start(driver)
        }
        onDispose { driver?.stop() }
    }
    LaunchedEffect(vehicle, driver) { driver?.let { it.mixer.vehicle = vehicle; it.touch() } }
    LaunchedEffect(Unit) {
        while (true) {
            delay(150)
            latency = driver?.takeIf { it.ready }?.latency ?: 0f
            if (vehicle.controls.any { it.kind == Kind.VALUE }) view.invalidate()
        }
    }
    LowLatencyWifi(app)
    if (view.tilts) Tilting(activity, view)
    DisposableEffect(Unit) {
        val listener = object : Pad.Listener {
            override fun axes(values: Map<String, Float>) = view.pad(values)
            override fun button(name: String, down: Boolean) = view.pad(name, down)
        }
        Pad.listener = listener
        onDispose { if (Pad.listener === listener) Pad.listener = null }
    }

    Box(Modifier.fillMaxSize().background(Color(0xFF15181A)).windowInsetsPadding(WindowInsets.displayCutout)) {
        AndroidView({ view }, Modifier.fillMaxSize())
        Row(Modifier.fillMaxWidth().padding(horizontal = 6.dp, vertical = 2.dp), Arrangement.spacedBy(4.dp), Alignment.CenterVertically) {
            IconButton({ if (editing) editing = false else back() }) { Icon(Icons.AutoMirrored.Rounded.ArrowBack, stringResource(R.string.back), tint = MaterialTheme.colorScheme.onSurface) }
            Text(vehicle.name, Modifier.weight(1f), MaterialTheme.colorScheme.onSurface, maxLines = 1, overflow = TextOverflow.Ellipsis, style = MaterialTheme.typography.titleMedium)
            if (editing) {
                if (selected != null && vehicle.controls.any { it.id == selected }) TextButton({ sheet = Sheet.CONTROL }) { Icon(Icons.Rounded.Tune, null); Text(" " + stringResource(R.string.control)) }
                TextButton({ sheet = Sheet.ADD }) { Icon(Icons.Rounded.Add, null); Text(" " + stringResource(R.string.add)) }
                TextButton({ sheet = Sheet.MOTORS }) { Text(stringResource(R.string.motors)) }
                IconButton({ sheet = Sheet.OPTIONS }) { Icon(Icons.Rounded.Settings, stringResource(R.string.vehicle_settings), tint = MaterialTheme.colorScheme.onSurface) }
                Button({ editing = false; selected = null }) { Icon(Icons.Rounded.Check, null); Text(" " + stringResource(R.string.done)) }
            } else {
                Text(when {
                    state is Session.State.Connecting -> stringResource(R.string.connecting_again, (state as Session.State.Connecting).name)
                    link == null -> stringResource(R.string.not_connected)
                    latency > 0 -> "${latency.roundToInt().coerceAtLeast(1)} ms"
                    else -> ""
                }, color = if (link == null || latency > 400) MaterialTheme.colorScheme.error else if (latency > 120) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.tertiary, maxLines = 1)
                brick?.let { Text("  ${it.percent} %  ", color = if (it.percent < 20) MaterialTheme.colorScheme.error else MaterialTheme.colorScheme.onSurfaceVariant) }
                IconButton({ editing = true }) { Icon(Icons.Rounded.Edit, stringResource(R.string.edit), tint = MaterialTheme.colorScheme.onSurface) }
                Button({
                    driver?.mixer?.halt() // before the controls go back, that would count as a touch
                    view.release()
                    if (program.isNotEmpty()) session.stop()
                    driver?.touch()
                    session.with { it.request("quiet") }
                }, colors = ButtonDefaults.buttonColors(Color(0xFFE5534B), Color.White)) { Text("STOP", fontWeight = FontWeight.Bold) }
            }
        }
        val message = when {
            editing || link == null -> null
            blocked -> stringResource(R.string.program_runs, program)
            else -> problem
        }
        if (message != null) Surface(Modifier.align(Alignment.Center), MaterialTheme.shapes.large, MaterialTheme.colorScheme.surfaceContainerHigh, shadowElevation = 6.dp) {
            Row(Modifier.padding(16.dp, 8.dp), Arrangement.spacedBy(12.dp), Alignment.CenterVertically) {
                Text(message)
                if (blocked) Button({ session.stop() }) { Text(stringResource(R.string.stop_program)) } else Button({ attempt++ }) { Text(stringResource(R.string.try_again)) }
            }
        }
        if (editing && vehicle.controls.isEmpty()) Text(stringResource(R.string.empty_vehicle), Modifier.align(Alignment.Center), MaterialTheme.colorScheme.onSurfaceVariant)
        SnackbarHost(snack, Modifier.align(Alignment.BottomCenter))
    }

    val change = { v: Vehicle -> app.garage.put(v) }
    when (sheet) {
        Sheet.ADD -> AddSheet(vehicle, { sheet = null }) { c -> change(vehicle.copy(controls = vehicle.controls + c)); selected = c.id; sheet = Sheet.CONTROL }
        Sheet.CONTROL -> vehicle.controls.find { it.id == selected }?.let { ControlSheet(app, vehicle, it, { sheet = null }, change) }
        Sheet.MOTORS -> MotorsSheet(app, vehicle, driver, { sheet = null }, change)
        Sheet.OPTIONS -> OptionsSheet(vehicle, { sheet = null }, change)
        null -> {}
    }
}

/** Name and text of a value on the screen */
private fun value(app: App, source: String, driver: Driver?): Pair<String, String> {
    val s = app.session.brick.value
    val port = source.substringBefore('.')
    return when {
        source == "battery" -> app.getString(R.string.battery) to (s?.let { "${it.percent} %" } ?: "\u2013")
        source == "latency" -> app.getString(R.string.latency) to (driver?.takeIf { it.ready }?.let { "${it.latency.roundToInt()} ms" } ?: "\u2013")
        source == "program" -> app.getString(R.string.program) to (s?.program?.ifEmpty { "\u2013" } ?: "\u2013")
        port.length == 1 && port[0] in 'A'..'D' -> {
            val m = driver?.motors?.getOrNull(port[0] - 'A')?.takeIf { it.connected }
            val speed = source.endsWith("speed")
            app.getString(if (speed) R.string.speed_of else R.string.position_of, port) to (m?.let { if (speed) "${it.speed}\u00B0/s" else "${it.position}\u00B0" } ?: "\u2013")
        }
        else -> s?.sensors?.find { it.port == port }.let { d ->
            app.getString(R.string.sensor_of, port) to (d?.let { "${it.values.getOrElse(source.substringAfter('.', "0").toIntOrNull() ?: 0) { "\u2013" }} ${it.units}" } ?: "\u2013")
        }
    }
}

@Composable
private fun FullScreen(activity: Activity) = DisposableEffect(Unit) {
    val before = activity.requestedOrientation
    activity.requestedOrientation = ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
    val bars = WindowCompat.getInsetsController(activity.window, activity.window.decorView)
    bars.systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
    bars.hide(WindowInsetsCompat.Type.systemBars())
    onDispose {
        activity.requestedOrientation = before
        bars.show(WindowInsetsCompat.Type.systemBars())
    }
}

/** Without this the Wi-Fi of the phone sleeps between packets, which costs up to 100 ms. */
@Composable
private fun LowLatencyWifi(app: App) = DisposableEffect(Unit) {
    @Suppress("DEPRECATION")
    val mode = if (Build.VERSION.SDK_INT >= 29) WifiManager.WIFI_MODE_FULL_LOW_LATENCY else WifiManager.WIFI_MODE_FULL_HIGH_PERF
    val lock = (app.getSystemService(Context.WIFI_SERVICE) as? WifiManager)?.createWifiLock(mode, "ev3-drive")
    runCatching { lock?.acquire() }
    onDispose { runCatching { if (lock?.isHeld == true) lock.release() } }
}

@Composable
private fun Tilting(activity: Activity, view: ControlsView) = DisposableEffect(Unit) {
    val sensors = activity.getSystemService(SensorManager::class.java)
    val listener = object : SensorEventListener {
        override fun onAccuracyChanged(s: Sensor?, accuracy: Int) {}
        override fun onSensorChanged(e: SensorEvent) {
            val (x, y, z) = e.values
            @Suppress("DEPRECATION")
            val (sx, sy) = when (activity.windowManager.defaultDisplay.rotation) {
                Surface.ROTATION_90 -> -y to x
                Surface.ROTATION_180 -> -x to -y
                Surface.ROTATION_270 -> y to -x
                else -> x to y
            }
            val side = Math.toDegrees(asin((-sx / 9.81f).coerceIn(-1f, 1f)).toDouble()).toFloat()
            view.tilt(side, -Math.toDegrees(atan2(sy, z).toDouble()).toFloat())
        }
    }
    val sensor = sensors.getDefaultSensor(Sensor.TYPE_GRAVITY) ?: sensors.getDefaultSensor(Sensor.TYPE_ACCELEROMETER)
    if (sensor != null) sensors.registerListener(listener, sensor, SensorManager.SENSOR_DELAY_GAME)
    onDispose { sensors.unregisterListener(listener) }
}
