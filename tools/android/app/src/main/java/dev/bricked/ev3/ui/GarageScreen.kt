@file:Suppress("DEPRECATION")

package dev.bricked.ev3.ui

import android.content.Intent
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Add
import androidx.compose.material.icons.rounded.MoreVert
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ExtendedFloatingActionButton
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import dev.bricked.ev3.App
import dev.bricked.ev3.R
import dev.bricked.ev3.drive.Body
import dev.bricked.ev3.drive.Control
import dev.bricked.ev3.drive.Role
import dev.bricked.ev3.drive.Style
import dev.bricked.ev3.drive.Templates
import dev.bricked.ev3.drive.Vehicle
import java.util.UUID
import kotlin.math.roundToInt
import org.json.JSONObject

@Composable
fun GarageScreen(app: App, open: (String, Boolean) -> Unit) {
    val vehicles by app.garage.vehicles.collectAsState()
    var creating by remember { mutableStateOf(false) }
    var removing by remember { mutableStateOf<Vehicle?>(null) }
    var saving by remember { mutableStateOf<Vehicle?>(null) }
    val import = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) runCatching {
            val text = app.contentResolver.openInputStream(uri)!!.use { it.readNBytesOrAll(1 shl 20).decodeToString() }
            app.garage.put(Vehicle.of(JSONObject(text), false))
        }.onFailure { app.session.say(app.getString(R.string.not_vehicle)) }
    }
    val export = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/json")) { uri ->
        val v = saving
        if (uri != null && v != null) runCatching { app.contentResolver.openOutputStream(uri)!!.use { it.write(v.json().toString(1).toByteArray()) } }.onFailure { app.session.say(it.message ?: "") }
    }

    Box(Modifier.fillMaxSize()) {
        if (vehicles.isEmpty()) Column(Modifier.fillMaxSize().padding(32.dp), Arrangement.spacedBy(14.dp, Alignment.CenterVertically), Alignment.CenterHorizontally) {
            Text(stringResource(R.string.no_vehicles), style = MaterialTheme.typography.titleLarge)
            Text(stringResource(R.string.no_vehicles_hint), color = MaterialTheme.colorScheme.onSurfaceVariant)
            Button({ creating = true }) { Text(stringResource(R.string.new_vehicle)) }
            OutlinedButton({ import.launch(arrayOf("*/*")) }) { Text(stringResource(R.string.import_vehicle)) }
        } else {
            LazyVerticalGrid(GridCells.Adaptive(300.dp), contentPadding = androidx.compose.foundation.layout.PaddingValues(16.dp, 8.dp, 16.dp, 96.dp),
                verticalArrangement = Arrangement.spacedBy(14.dp), horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                items(vehicles, { it.id }) { v ->
                    Card({ open(v.id, false) }) {
                        Preview(v)
                        Row(Modifier.padding(start = 16.dp), verticalAlignment = Alignment.CenterVertically) {
                            Column(Modifier.weight(1f)) {
                                Text(v.name, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                                Text(stringResource(R.string.uses_motors, v.motors.mapIndexedNotNull { i, m -> if (m.inputs.isEmpty()) null else 'A' + i }.joinToString(" ").ifEmpty { "\u2013" }),
                                    style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                            }
                            var menu by remember { mutableStateOf(false) }
                            Box {
                                IconButton({ menu = true }) { Icon(Icons.Rounded.MoreVert, stringResource(R.string.more)) }
                                DropdownMenu(menu, { menu = false }) {
                                    DropdownMenuItem({ Text(stringResource(R.string.edit)) }, { menu = false; open(v.id, true) })
                                    DropdownMenuItem({ Text(stringResource(R.string.duplicate)) }, { menu = false; app.garage.put(v.copy(id = UUID.randomUUID().toString(), name = v.name + " 2")) })
                                    DropdownMenuItem({ Text(stringResource(R.string.share)) }, {
                                        menu = false
                                        app.startActivity(Intent.createChooser(Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TITLE, v.name).putExtra(Intent.EXTRA_TEXT, v.json().toString(1)), v.name).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
                                    })
                                    DropdownMenuItem({ Text(stringResource(R.string.save_file)) }, { menu = false; saving = v; export.launch(v.name.filter { it.isLetterOrDigit() || it in " -_" } + ".ev3vehicle.json") })
                                    DropdownMenuItem({ Text(stringResource(R.string.delete)) }, { menu = false; removing = v })
                                }
                            }
                        }
                    }
                }
                item { OutlinedButton({ import.launch(arrayOf("*/*")) }) { Text(stringResource(R.string.import_vehicle)) } }
            }
            ExtendedFloatingActionButton({ Text(stringResource(R.string.new_vehicle)) }, { Icon(Icons.Rounded.Add, null) }, { creating = true }, Modifier.align(Alignment.BottomEnd).padding(16.dp))
        }
    }
    removing?.let { v -> Confirm(stringResource(R.string.delete), stringResource(R.string.delete_question, v.name), stringResource(R.string.delete), { removing = null }) { app.garage.remove(v.id) } }
    if (creating) NewVehicle(app, { creating = false }) { v, edit ->
        app.garage.put(v)
        creating = false
        open(v.id, edit)
    }
}

private fun java.io.InputStream.readNBytesOrAll(limit: Int): ByteArray {
    val out = java.io.ByteArrayOutputStream()
    val part = ByteArray(8192)
    while (out.size() < limit) {
        val n = read(part)
        if (n < 0) break
        out.write(part, 0, n)
    }
    return out.toByteArray()
}

/** The controls as they will be on the screen */
@Composable
private fun Preview(v: Vehicle) = AndroidView({ context ->
    ControlsView(context, object : ControlsView.Listener {
        override fun input(source: String, value: Float) {}
        override fun press(c: Control, down: Boolean) {}
        override fun select(id: String?) {}
        override fun changed(c: Control) {}
    }).apply {
        keepScreenOn = false
        isEnabled = false
        importantForAccessibility = android.view.View.IMPORTANT_FOR_ACCESSIBILITY_NO
        setBackgroundColor(0xFF15181A.toInt())
        setOnTouchListener { _, _ -> false }
    }
}, Modifier.fillMaxWidth().aspectRatio(2.1f).clipToBounds(), update = { it.vehicle = v; it.scale(0.42f) })

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun NewVehicle(app: App, close: () -> Unit, done: (Vehicle, Boolean) -> Unit) = ModalBottomSheet(close, sheetState = rememberModalBottomSheetState(true)) {
    val standard = stringResource(R.string.my_vehicle)
    var name by remember { mutableStateOf(standard) }
    var body by remember { mutableStateOf(Body.TANK) }
    var style by remember { mutableStateOf(Style.STICK) }
    var roles by remember { mutableStateOf(listOf(Role.NONE, Role.LEFT, Role.RIGHT, Role.NONE)) }
    var inverted by remember { mutableStateOf(List(4) { false }) }
    var drive by remember { mutableStateOf(Templates.Limits(1f, 100, 100)) }
    var tools by remember { mutableStateOf(Templates.Limits(0.5f, 0, 0)) }
    var horn by remember { mutableStateOf(true) }
    var screen by remember { mutableStateOf(false) }
    var sensors by remember { mutableStateOf(emptySet<Int>()) }
    val brick by app.session.brick.collectAsState()
    val plan = Templates.Plan(name.trim().ifEmpty { standard }, body, style, roles, inverted, drive, tools, horn, screen, sensors.sorted())

    Column(Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 20.dp).padding(bottom = 28.dp), Arrangement.spacedBy(14.dp)) {
        Text(stringResource(R.string.new_vehicle), style = MaterialTheme.typography.titleLarge)
        Field(stringResource(R.string.name), name) { name = it }
        Section(stringResource(R.string.how_turns)) {
            Choice(listOf(Body.TANK to stringResource(R.string.tank), Body.CAR to stringResource(R.string.car), Body.OTHER to stringResource(R.string.other)), body) { new ->
                body = new
                if (style !in Templates.styles(new)) style = Style.STICK
                // the same ports go on with the new kind
                roles = roles.map { r ->
                    when {
                        new == Body.OTHER && r !in new.roles -> Role.NONE
                        new == Body.CAR && r == Role.LEFT || new == Body.TANK && r == Role.STEER -> if (new == Body.CAR) Role.DRIVE else Role.RIGHT
                        new == Body.CAR && r == Role.RIGHT || new == Body.TANK && r == Role.DRIVE -> if (new == Body.CAR) Role.STEER else Role.LEFT
                        else -> r
                    }
                }
            }
            Hint(stringResource(when (body) { Body.TANK -> R.string.tank_hint; Body.CAR -> R.string.car_hint; Body.OTHER -> R.string.other_hint }))
        }
        Section(stringResource(R.string.motors)) {
            for (i in 0..3) {
                val port = ('A' + i).toString()
                val connected = brick?.motors?.find { it.port == port }?.name?.removePrefix("lego-")
                Pick(port + (connected?.let { " \u00B7 $it" } ?: ""), body.roles.map { it to stringResource(when (it) {
                    Role.NONE -> R.string.role_none
                    Role.LEFT -> R.string.left_motor
                    Role.RIGHT -> R.string.right_motor
                    Role.DRIVE -> R.string.drive_motor
                    Role.STEER -> R.string.steer_motor
                    Role.BUTTONS -> R.string.role_buttons
                    Role.SLIDER -> R.string.role_slider
                    Role.ANGLE -> R.string.role_angle
                }) }, roles[i]) { r -> roles = roles.mapIndexed { n, old -> if (n == i) r else old } }
                if (roles[i] != Role.NONE) Check(stringResource(R.string.turns_back), inverted[i]) { v -> inverted = inverted.mapIndexed { n, old -> if (n == i) v else old } }
            }
            if (!plan.complete) Text(stringResource(if (body == Body.CAR) R.string.needs_car else R.string.needs_tank), color = MaterialTheme.colorScheme.error)
        }
        if (body != Body.OTHER) {
            Section(stringResource(R.string.driving)) {
                Pick(stringResource(R.string.steering), Templates.styles(body).map { it to stringResource(when (it) {
                    Style.STICK -> R.string.style_stick
                    Style.SPLIT -> R.string.style_split
                    Style.SLIDERS -> R.string.style_sliders
                    Style.WHEEL -> R.string.style_wheel
                    Style.TILT -> R.string.style_tilt
                }) }, style) { style = it }
                LimitsEditor(drive) { drive = it }
            }
        }
        if (roles.any { it == Role.BUTTONS || it == Role.SLIDER || it == Role.ANGLE }) Section(stringResource(R.string.other_motors)) { LimitsEditor(tools) { tools = it } }
        Section(stringResource(R.string.show_sensors)) {
            Row(Modifier.horizontalScroll(rememberScrollState()), Arrangement.spacedBy(8.dp)) {
                for (port in 1..4) {
                    val connected = brick?.sensors?.find { it.port == port.toString() }?.name?.removePrefix("lego-")
                    FilterChip(port in sensors, { sensors = if (port in sensors) sensors - port else sensors + port }, { Text(port.toString() + (connected?.let { " \u00B7 $it" } ?: "")) })
                }
            }
        }
        Check(stringResource(R.string.horn), horn) { horn = it }
        Check(stringResource(R.string.show_display), screen) { screen = it }
        Hint(stringResource(R.string.change_later))
        // without motors there is nothing to drive yet
        Button({ done(Templates.create(plan), roles.all { it == Role.NONE }) }, Modifier.fillMaxWidth().height(52.dp), enabled = plan.complete) { Text(stringResource(R.string.create)) }
        Spacer(Modifier.height(4.dp))
    }
}

@Composable
private fun Hint(text: String) = Text(text, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)

@Composable
private fun LimitsEditor(l: Templates.Limits, change: (Templates.Limits) -> Unit) {
    Amount(stringResource(R.string.max_speed), l.speed, 0.05f..1f, "${(l.speed * 100).roundToInt()} %") { change(l.copy(speed = (it * 20).roundToInt() / 20f)) }
    Amount(stringResource(R.string.ramp), l.ramp.toFloat(), 0f..3000f, "${l.ramp} ms") { change(l.copy(ramp = (it / 50).roundToInt() * 50)) }
    Amount(stringResource(R.string.down), l.down.toFloat(), 0f..3000f, "${l.down} ms") { change(l.copy(down = (it / 50).roundToInt() * 50)) }
}
