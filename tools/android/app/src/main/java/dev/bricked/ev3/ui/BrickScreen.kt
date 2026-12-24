package dev.bricked.ev3.ui

import android.graphics.Bitmap
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.waitForUpOrCancellation
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.scale
import androidx.compose.ui.graphics.vector.PathParser
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.CustomAccessibilityAction
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.customActions
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.IntSize
import androidx.compose.ui.unit.dp
import dev.bricked.ev3.App
import dev.bricked.ev3.BrickState
import dev.bricked.ev3.Device
import dev.bricked.ev3.R
import dev.bricked.ev3.Session

@Composable
fun BrickScreen(app: App, choose: () -> Unit) {
    val state by app.session.state.collectAsState()
    val brick by app.session.brick.collectAsState()
    val link = (state as? Session.State.On)?.link ?: return NotConnected(app, choose)
    var display by rememberSaveable { mutableStateOf(true) }
    var buttons by rememberSaveable { mutableStateOf(true) }
    var ports by rememberSaveable { mutableStateOf(true) }
    val picture = if (display) rememberScreen(link, 100) else null

    Column(Modifier.verticalScroll(rememberScrollState()).padding(16.dp).fillMaxWidth(), Arrangement.spacedBy(14.dp), Alignment.CenterHorizontally) {
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            FilterChip(display, { display = !display }, { Text(stringResource(R.string.display)) })
            FilterChip(buttons, { buttons = !buttons }, { Text(stringResource(R.string.buttons)) })
            FilterChip(ports, { ports = !ports }, { Text(stringResource(R.string.ports)) })
        }
        if (display || buttons) Brick(brick, picture, display, buttons) { key, time -> app.session.with { it.request("key", key, time.toString()) } }
        brick?.let { b ->
            Text(stringResource(R.string.battery_state, b.percent, b.volts), color = MaterialTheme.colorScheme.onSurfaceVariant)
            if (b.program.isNotEmpty()) Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Text(stringResource(R.string.runs, b.program))
                Button({ app.session.stop() }) { Text(stringResource(R.string.stop)) }
            }
            if (ports) Devices(b)
        }
    }
}

private class Key(val name: String, val area: Rect, val cap: String, val mark: String, val dark: Boolean = false) {
    val shape: Path = PathParser().parsePathString(cap).toPath()
    val sign: Path? = mark.takeIf { it.isNotEmpty() }?.let { PathParser().parsePathString(it).toPath() }
}

// The same drawing as in the extensions of the editors
private val keys = listOf(
    Key("back", Rect(14f, 190f, 80f, 224f), "M28 196h38q6 0 6 6v10q0 6 -6 6h-38q-6 0 -6 -6v-10q0 -6 6 -6z", "M43 202l-5 5 5 5M38 207h12", true),
    Key("up", Rect(88f, 194f, 152f, 228f), "M96 200h48q6 0 5 6l-3 14q-1 4 -5 4h-42q-4 0 -5 -4l-3 -14q-1 -6 5 -6z", "M120 206l7 10h-14z"),
    Key("left", Rect(42f, 226f, 94f, 280f), "M50 234q0 -6 6 -5l32 3q4 1 4 5v30q0 4 -4 5l-32 3q-6 1 -6 -5z", "M61 252l12 -8v16z"),
    Key("right", Rect(146f, 226f, 198f, 280f), "M190 234q0 -6 -6 -5l-32 3q-4 1 -4 5v30q0 4 4 5l32 3q6 1 6 -5z", "M179 252l-12 -8v16z"),
    Key("down", Rect(88f, 276f, 152f, 312f), "M96 304h48q6 0 5 -6l-3 -14q-1 -4 -5 -4h-42q-4 0 -5 4l-3 14q-1 6 5 6z", "M120 298l7 -10h-14z"),
    Key("enter", Rect(94f, 228f, 146f, 276f), "M106 232h28q6 0 6 6v28q0 6 -6 6h-28q-6 0 -6 -6v-28q0 -6 6 -6z", "", true),
)

@Composable
private fun Brick(state: BrickState?, picture: Bitmap?, display: Boolean, buttons: Boolean, press: (String, Long) -> Unit) {
    var down by remember { mutableStateOf<String?>(null) }
    val haptic = LocalHapticFeedback.current
    val shift = if (display) 0f else -158f
    val bottom = if (buttons) 322f + shift else 201f
    val height = bottom - 20
    val text = stringResource(R.string.tab_brick)
    Canvas(Modifier.widthIn(max = 380.dp).fillMaxWidth().aspectRatio(240f / height).semantics {
        contentDescription = text
        customActions = keys.map { k -> CustomAccessibilityAction(k.name) { press(k.name, 80); true } }
    }.pointerInput(display, buttons) {
        if (buttons) awaitEachGesture {
            val first = awaitFirstDown()
            val k = size.width / 240f
            val at = Offset(first.position.x / k, first.position.y / k + 20 - shift)
            val key = keys.find { it.area.contains(at) } ?: return@awaitEachGesture
            first.consume()
            down = key.name
            haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
            val since = System.currentTimeMillis()
            val up = waitForUpOrCancellation()
            down = null
            // a button that is held here is held on the brick, too
            if (up != null) press(key.name, (System.currentTimeMillis() - since).coerceIn(80, 6000))
        }
    }) {
        val k = size.width / 240f
        scale(k, k, Offset.Zero) {
            drawContext.transform.translate(0f, -20f)
            drawRoundRect(Color(0xFFE0E0DD), Offset(4f, 22f), Size(232f, bottom - 22), CornerRadius(14f))
            drawRoundRect(Color(0xFFA9ABA8), Offset(4f, 22f), Size(232f, bottom - 22), CornerRadius(14f), Stroke(1f))
            if (display) {
                drawRoundRect(Color(0xFF3B3F42), Offset(21f, 39f), Size(198f, 148f), CornerRadius(8f))
                drawRect(Color(lcdLight), Offset(31f, 49f), Size(178f, 128f))
                picture?.let { drawImage(it.asImageBitmap(), IntOffset.Zero, IntSize(178, 128), IntOffset(31, 49), IntSize(178, 128), filterQuality = FilterQuality.None) }
            }
            if (buttons) {
                drawContext.transform.translate(0f, shift)
                val light = if (state?.program?.isNotEmpty() == true) Color(0xFFF0A020) else Color(0xFF55C23A)
                drawRoundRect(light, Offset(95.5f, 227.5f), Size(49f, 49f), CornerRadius(10f), Stroke(3f))
                for (key in keys) {
                    val pressed = down == key.name
                    drawPath(key.shape, if (key.dark) Color(if (pressed) 0xFF3C3F41 else 0xFF55595C) else Color(if (pressed) 0xFFC9CBC8 else 0xFFF1F1EE))
                    drawPath(key.shape, if (key.dark) Color(0xFF3C3F41) else Color(0xFFA9ABA8), style = Stroke(1f))
                    key.sign?.let { if (key.dark) drawPath(it, Color(0xFFE8E8E6), style = Stroke(2f, cap = StrokeCap.Round)) else drawPath(it, Color(0xFF6D7072)) }
                }
            }
        }
    }
}

@Composable
private fun Devices(b: BrickState) = Column(Modifier.widthIn(max = 640.dp).fillMaxWidth()) {
    val history = remember { mutableStateMapOf<String, List<Float>>() }
    val all = b.motors + b.sensors
    LaunchedEffect(b) { for (d in all) history[d.port + d.name] = (history[d.port + d.name].orEmpty() + d.value).takeLast(80) }
    if (all.isEmpty()) Text(stringResource(R.string.no_devices), color = MaterialTheme.colorScheme.onSurfaceVariant)
    for (d in all) {
        DeviceRow(d, d.port[0] in 'A'..'D', history[d.port + d.name].orEmpty())
        HorizontalDivider()
    }
}

@Composable
private fun DeviceRow(d: Device, motor: Boolean, history: List<Float>) = Row(Modifier.fillMaxWidth().padding(vertical = 10.dp), Arrangement.spacedBy(12.dp), Alignment.CenterVertically) {
    Text(d.port, fontWeight = FontWeight.Bold, style = MaterialTheme.typography.titleMedium)
    Column(Modifier.weight(1f)) {
        Text(d.name.removePrefix("lego-"), maxLines = 1, overflow = TextOverflow.Ellipsis)
        if (d.detail.isNotEmpty()) Text(d.detail, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    val line = MaterialTheme.colorScheme.primary
    Box(Modifier.width(80.dp).height(30.dp)) {
        Canvas(Modifier.fillMaxWidth().height(30.dp)) {
            if (history.size < 2) return@Canvas
            val low = history.min()
            val span = (history.max() - low).takeIf { it > 0 } ?: 1f
            val path = Path()
            history.forEachIndexed { i, v ->
                val x = size.width * i / 79
                val y = size.height * (0.95f - 0.9f * (v - low) / span)
                if (i == 0) path.moveTo(x, y) else path.lineTo(x, y)
            }
            drawPath(path, line, style = Stroke(2.dp.toPx()))
        }
    }
    Text(if (motor) "${d.values[0]}\u00B0\n${d.values[1]}\u00B0/s" else "${d.values.take(4).joinToString("  ")} ${d.units}", fontWeight = FontWeight.Medium, maxLines = 2)
}
