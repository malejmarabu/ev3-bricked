@file:Suppress("DEPRECATION")

package dev.bricked.ev3.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material3.Button
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedCard
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import dev.bricked.ev3.App
import dev.bricked.ev3.Pad
import dev.bricked.ev3.R
import dev.bricked.ev3.drive.Act
import dev.bricked.ev3.drive.Action
import dev.bricked.ev3.drive.Control
import dev.bricked.ev3.drive.Driver
import dev.bricked.ev3.drive.Halt
import dev.bricked.ev3.drive.Input
import dev.bricked.ev3.drive.Kind
import dev.bricked.ev3.drive.Mode
import dev.bricked.ev3.drive.MotorSetup
import dev.bricked.ev3.drive.Target
import dev.bricked.ev3.drive.Templates
import dev.bricked.ev3.drive.Vehicle
import java.util.UUID
import kotlin.math.roundToInt
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun Sheet(title: String, close: () -> Unit, content: @Composable ColumnScope.() -> Unit) = ModalBottomSheet(close, sheetState = rememberModalBottomSheetState(true)) {
    Column(Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 20.dp).padding(bottom = 24.dp), Arrangement.spacedBy(12.dp)) {
        Text(title, style = MaterialTheme.typography.titleLarge)
        content()
    }
}

@Composable
private fun name(k: Kind) = stringResource(when (k) {
    Kind.JOYSTICK -> R.string.kind_joystick
    Kind.DPAD -> R.string.kind_dpad
    Kind.TILT -> R.string.kind_tilt
    Kind.SLIDER -> R.string.kind_slider
    Kind.WHEEL -> R.string.kind_wheel
    Kind.BUTTON -> R.string.kind_button
    Kind.VALUE -> R.string.kind_value
    Kind.SCREEN -> R.string.kind_screen
})

/** A number behind the name when there are more of the same kind */
@Composable
private fun name(v: Vehicle, c: Control): String {
    if (c.label.isNotEmpty()) return "${name(c.kind)} ${c.label}"
    val same = v.controls.filter { it.kind == c.kind }
    return name(c.kind) + if (same.size > 1) " ${same.indexOfFirst { it.id == c.id } + 1}" else ""
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun AddSheet(v: Vehicle, close: () -> Unit, add: (Control) -> Unit) = Sheet(stringResource(R.string.add_control), close) {
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        for (k in Kind.entries) OutlinedButton({
            val (w, h) = when (k) {
                Kind.JOYSTICK, Kind.WHEEL -> 0.28f to 0.56f
                Kind.DPAD -> 0.24f to 0.5f
                Kind.SLIDER -> 0.12f to 0.6f
                Kind.TILT -> 0.18f to 0.34f
                Kind.SCREEN -> 0.24f to 0.38f
                else -> 0.12f to 0.2f
            }
            val (x, y) = Templates.place(v, w, h)
            add(Control(UUID.randomUUID().toString().take(8), k, x, y, w, h))
        }) { Text(name(k)) }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun ControlSheet(app: App, v: Vehicle, c: Control, close: () -> Unit, change: (Vehicle) -> Unit) = Sheet(name(v, c), close) {
    val set = { n: Control -> change(v.replace(n)) }
    if (c.kind != Kind.SCREEN) {
        Field(stringResource(R.string.label), c.label) { set(c.copy(label = it.take(60))) }
        FlowRow(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            palette.forEachIndexed { i, color ->
                val text = stringResource(R.string.color, i + 1)
                Box(Modifier.size(40.dp).semantics { contentDescription = text }.background(Color(color), CircleShape)
                    .then(if (c.color == i) Modifier.border(3.dp, MaterialTheme.colorScheme.onSurface, CircleShape) else Modifier).clickable { set(c.copy(color = i)) })
            }
        }
    }
    if (c.kind == Kind.SLIDER) {
        Check(stringResource(R.string.vertical), c.vertical) { set(if (it != c.vertical) c.copy(vertical = it, w = c.h / 2.1f, h = (c.w * 2.1f).coerceAtMost(1 - c.y)).let { n -> n.copy(x = n.x.coerceIn(0f, 1 - n.w)) } else c) }
        Check(stringResource(R.string.limiter), c.limiter, stringResource(R.string.limiter_hint)) { set(c.copy(limiter = it)) }
        if (!c.limiter) Check(stringResource(R.string.one_way), c.oneWay, stringResource(R.string.one_way_hint)) { set(c.copy(oneWay = it)) }
    }
    if ((c.kind == Kind.SLIDER && !c.limiter) || c.kind == Kind.WHEEL) Check(stringResource(R.string.spring), c.spring) { set(c.copy(spring = it)) }
    if (c.kind == Kind.WHEEL || c.kind == Kind.TILT) Amount(stringResource(R.string.full_angle), c.angle.toFloat(), 10f..(if (c.kind == Kind.WHEEL) 270f else 80f), "${c.angle}\u00B0") { set(c.copy(angle = it.roundToInt())) }
    if (c.kind in listOf(Kind.JOYSTICK, Kind.SLIDER, Kind.WHEEL, Kind.TILT) && !c.limiter) {
        Amount(stringResource(R.string.dead), c.dead, 0f..0.4f, "${(c.dead * 100).roundToInt()} %") { set(c.copy(dead = it)) }
        Amount(stringResource(R.string.curve), c.curve, 0f..1f, "${(c.curve * 100).roundToInt()} %") { set(c.copy(curve = it)) }
    }
    if (c.kind == Kind.VALUE) {
        val sources = listOf("battery" to stringResource(R.string.battery), "latency" to stringResource(R.string.latency), "program" to stringResource(R.string.program)) +
            ('1'..'4').flatMap { port ->
                val many = app.session.brick.value?.sensors?.find { it.port == port.toString() }?.values?.size ?: 1
                val name = stringResource(R.string.sensor_of, port.toString())
                (0 until many.coerceIn(1, 8)).map { "$port.$it" to if (many > 1) "$name (${it + 1})" else name }
            } +
            ('A'..'D').flatMap { listOf("$it.position" to stringResource(R.string.position_of, it.toString()), "$it.speed" to stringResource(R.string.speed_of, it.toString())) }
        Pick(stringResource(R.string.shows), sources, c.source) { set(c.copy(source = it)) }
    }
    val pads = when (c.kind) {
        Kind.JOYSTICK, Kind.DPAD -> listOf("left" to stringResource(R.string.pad_left), "right" to stringResource(R.string.pad_right), "hat" to stringResource(R.string.pad_hat))
        Kind.SLIDER, Kind.WHEEL -> listOf("lx", "ly", "rx", "ry", "lt", "rt").map { it to it.uppercase() }
        Kind.BUTTON, Kind.TILT -> Pad.buttonNames.map { it to it.uppercase() }
        else -> emptyList()
    }
    if (pads.isNotEmpty()) Pick(stringResource(R.string.gamepad), listOf("" to stringResource(R.string.none)) + pads, c.pad) { set(c.copy(pad = it)) }
    if (c.kind == Kind.BUTTON) {
        Check(stringResource(R.string.toggle), c.toggle) { set(c.copy(toggle = it)) }
        Section(stringResource(R.string.on_press)) {
            c.actions.forEachIndexed { i, a ->
                key(i, a.act, c.actions.size) { // the fields keep their text
                    ActionEditor(a, { set(c.copy(actions = c.actions.filterIndexed { n, _ -> n != i })) }) { new -> set(c.copy(actions = c.actions.mapIndexed { n, old -> if (n == i) new else old })) }
                }
            }
            Pick<Act?>(stringResource(R.string.add_action), Act.entries.map { it to name(it) }, null) { act ->
                if (act != null) {
                    val a = when (act) {
                        Act.TONE -> Action(act, a = 440, b = 300)
                        Act.TURN -> Action(act, "50", 0, 90)
                        Act.LED -> Action(act, "green")
                        Act.KEY -> Action(act, "enter")
                        else -> Action(act)
                    }
                    // otherwise the program that it starts would end the driving
                    change(v.replace(c.copy(actions = c.actions + a)).copy(together = v.together || act == Act.RUN))
                }
            }
        }
    }
    if (c.kind.axes.isNotEmpty() && !c.limiter) {
        val turned = v.motors.mapIndexedNotNull { i, m -> if (m.inputs.any { it.source.substringBeforeLast('.') == c.id }) 'A' + i else null }
        Text(stringResource(R.string.turns_motors, turned.joinToString(" ").ifEmpty { "\u2013" }), color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    TextButton({ close(); change(v.without(c.id)) }) { Text(stringResource(R.string.remove_control), color = MaterialTheme.colorScheme.error) }
}

@Composable
private fun name(a: Act) = stringResource(when (a) {
    Act.RUN -> R.string.act_run
    Act.STOP -> R.string.act_stop
    Act.TURN -> R.string.act_turn
    Act.TONE -> R.string.act_tone
    Act.PLAY -> R.string.act_play
    Act.LED -> R.string.act_led
    Act.SEND -> R.string.act_send
    Act.KEY -> R.string.act_key
    Act.SHELL -> R.string.act_shell
    Act.ZERO -> R.string.act_zero
})

@Composable
private fun ActionEditor(a: Action, remove: () -> Unit, change: (Action) -> Unit) = OutlinedCard {
    Column(Modifier.padding(12.dp), Arrangement.spacedBy(8.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(name(a.act), Modifier.weight(1f))
            IconButton(remove) { Icon(Icons.Rounded.Close, stringResource(R.string.delete)) }
        }
        val ports = (0..3).map { it to ('A' + it).toString() }
        when (a.act) {
            Act.RUN -> Field(stringResource(R.string.path_program), a.text) { change(a.copy(text = it.trim())) }
            Act.PLAY -> Field(stringResource(R.string.path_sound), a.text) { change(a.copy(text = it.trim())) }
            Act.SEND -> Field(stringResource(R.string.text), a.text) { change(a.copy(text = it)) }
            Act.SHELL -> Field(stringResource(R.string.command), a.text) { change(a.copy(text = it)) }
            Act.TONE -> Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                NumberField(stringResource(R.string.hertz), a.a, Modifier.weight(1f)) { change(a.copy(a = it)) }
                NumberField(stringResource(R.string.milliseconds), a.b, Modifier.weight(1f)) { change(a.copy(b = it)) }
            }
            Act.TURN -> {
                Choice(ports, a.a) { change(a.copy(a = it)) }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    NumberField(stringResource(R.string.degrees), a.b, Modifier.weight(1f)) { change(a.copy(b = it)) }
                    NumberField(stringResource(R.string.speed_percent), a.text.toIntOrNull() ?: 50, Modifier.weight(1f)) { change(a.copy(text = it.toString())) }
                }
            }
            Act.ZERO -> Choice(ports, a.a) { change(a.copy(a = it)) }
            Act.LED -> Choice(listOf("green" to stringResource(R.string.green), "orange" to stringResource(R.string.orange), "red" to stringResource(R.string.red), "off" to stringResource(R.string.off)), a.text) { change(a.copy(text = it)) }
            Act.KEY -> Pick(stringResource(R.string.act_key), listOf("enter", "back", "up", "down", "left", "right").map { it to it }, a.text) { change(a.copy(text = it)) }
            Act.STOP -> {}
        }
    }
}

@Composable
fun MotorsSheet(app: App, v: Vehicle, driver: Driver?, close: () -> Unit, change: (Vehicle) -> Unit) = Sheet(stringResource(R.string.motors), close) {
    var i by remember { mutableIntStateOf(v.motors.indexOfFirst { it.inputs.isNotEmpty() }.coerceAtLeast(0)) }
    val m = v.motors[i]
    val set = { n: MotorSetup -> change(v.motor(i, n)) }
    val scope = rememberCoroutineScope()
    var tick by remember { mutableIntStateOf(0) }
    LaunchedEffect(Unit) { while (true) { delay(200); tick++ } }

    Choice((0..3).map { it to ('A' + it).toString() }, i) { i = it }
    val now = tick.let { driver?.takeIf { d -> d.ready }?.motors?.getOrNull(i) }
    Text(when {
        now == null -> stringResource(R.string.connect_to_test)
        !now.connected -> stringResource(R.string.no_motor)
        else -> stringResource(R.string.motor_now, now.position, now.speed)
    }, color = MaterialTheme.colorScheme.onSurfaceVariant)
    if (now?.connected == true && driver != null) Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        val test = { power: Int -> scope.launch {
            driver.mixer.override[i] = Target(Target.POWER, if (m.invert) -power else power)
            driver.touch()
            try { delay(500) } finally {
                driver.mixer.override.remove(i)
                driver.touch()
            }
        } }
        OutlinedButton({ test(-400) }) { Text(stringResource(R.string.test_back)) }
        OutlinedButton({ test(400) }) { Text(stringResource(R.string.test_forward)) }
    }

    Section(stringResource(R.string.turned_by)) {
        val axes = v.controls.filter { !it.limiter }.flatMap { c ->
            c.kind.axes.map { a -> "${c.id}.$a" to name(v, c) + when (a) { "x" -> " \u2194"; "y" -> " \u2195"; else -> "" } }
        }
        if (axes.isEmpty()) Text(stringResource(R.string.no_controls))
        m.inputs.forEachIndexed { n, input ->
            Row(verticalAlignment = Alignment.CenterVertically) {
                Pick(stringResource(R.string.control), axes, input.source, Modifier.weight(1f)) { s -> set(m.copy(inputs = m.inputs.mapIndexed { k, old -> if (k == n) old.copy(source = s) else old })) }
                IconButton({ set(m.copy(inputs = m.inputs.filterIndexed { k, _ -> k != n })) }) { Icon(Icons.Rounded.Close, stringResource(R.string.delete)) }
            }
            Amount(stringResource(R.string.strength), input.gain, -1f..1f, "${(input.gain * 100).roundToInt()} %") { g ->
                set(m.copy(inputs = m.inputs.mapIndexed { k, old -> if (k == n) old.copy(gain = (g * 20).roundToInt() / 20f) else old }))
            }
        }
        if (axes.isNotEmpty()) OutlinedButton({ set(m.copy(inputs = m.inputs + Input(axes.first().first, 1f))) }) { Text(stringResource(R.string.add_input)) }
    }
    HorizontalDivider()
    Section(stringResource(R.string.mode)) {
        Choice(listOf(Mode.POWER to stringResource(R.string.mode_power), Mode.SPEED to stringResource(R.string.mode_speed), Mode.POSITION to stringResource(R.string.mode_position)), m.mode) { set(m.copy(mode = it)) }
        Text(stringResource(when (m.mode) { Mode.POWER -> R.string.mode_power_hint; Mode.SPEED -> R.string.mode_speed_hint; Mode.POSITION -> R.string.mode_position_hint }),
            style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    Check(stringResource(R.string.turns_back), m.invert) { set(m.copy(invert = it)) }
    Amount(stringResource(R.string.max_speed), m.limit, 0.05f..1f, "${(m.limit * 100).roundToInt()} %") { set(m.copy(limit = it)) }
    if (m.mode == Mode.POSITION) {
        Amount(stringResource(R.string.range), m.range.toFloat(), 5f..360f, "\u00B1${m.range}\u00B0") { set(m.copy(range = it.roundToInt())) }
        if (now?.connected == true && driver != null) {
            var searching by remember { mutableStateOf(false) }
            Text(stringResource(R.string.middle_hint), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button({
                    searching = true
                    scope.launch {
                        val ok = runCatching { driver.findMiddle(i) }.getOrDefault(false)
                        app.session.say(app.getString(if (ok) R.string.middle_found else R.string.middle_not_found))
                        searching = false
                    }
                }, enabled = !searching) { Text(stringResource(R.string.find_middle)) }
                OutlinedButton({ app.session.act(Action(Act.ZERO, a = i)) }, enabled = !searching) { Text(stringResource(R.string.set_middle)) }
            }
        }
    } else {
        Amount(stringResource(R.string.ramp), m.ramp.toFloat(), 0f..3000f, "${m.ramp} ms") { set(m.copy(ramp = (it / 50).roundToInt() * 50)) }
        Amount(stringResource(R.string.down), m.down.toFloat(), 0f..3000f, "${m.down} ms") { set(m.copy(down = (it / 50).roundToInt() * 50)) }
        Text(stringResource(R.string.ramp_hint), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Section(stringResource(R.string.when_released)) {
            Choice(listOf(Halt.COAST to stringResource(R.string.coast), Halt.BRAKE to stringResource(R.string.brake), Halt.HOLD to stringResource(R.string.hold)), m.halt) { set(m.copy(halt = it)) }
        }
    }
}

@Composable
fun OptionsSheet(v: Vehicle, close: () -> Unit, change: (Vehicle) -> Unit) = Sheet(stringResource(R.string.vehicle_settings), close) {
    Field(stringResource(R.string.name), v.name) { if (it.isNotBlank()) change(v.copy(name = it.take(60))) }
    Check(stringResource(R.string.together), v.together, stringResource(R.string.together_hint)) { change(v.copy(together = it)) }
}
