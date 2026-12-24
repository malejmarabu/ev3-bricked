package dev.bricked.ev3.ui

import android.graphics.Bitmap
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.selection.toggleable
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ExposedDropdownMenuAnchorType
import androidx.compose.material3.ExposedDropdownMenuBox
import androidx.compose.material3.ExposedDropdownMenuDefaults
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Slider
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import dev.bricked.ev3.R
import dev.bricked.ev3.link.Link
import kotlinx.coroutines.flow.catch

@Composable
fun Theme(dark: Boolean = isSystemInDarkTheme(), content: @Composable () -> Unit) = MaterialTheme(
    if (dark) darkColorScheme(
        primary = Color(0xFFF5B34A), onPrimary = Color(0xFF432C00), primaryContainer = Color(0xFF5F4100), onPrimaryContainer = Color(0xFFFFDEAC),
        secondary = Color(0xFFB7C9D9), onSecondary = Color(0xFF22323F), secondaryContainer = Color(0xFF384956), onSecondaryContainer = Color(0xFFD3E5F5),
        tertiary = Color(0xFF9CD49F), onTertiary = Color(0xFF003914), tertiaryContainer = Color(0xFF1D5128), onTertiaryContainer = Color(0xFFB8F1B9),
        background = Color(0xFF15181A), onBackground = Color(0xFFE3E2DF), surface = Color(0xFF15181A), onSurface = Color(0xFFE3E2DF),
        surfaceVariant = Color(0xFF43474A), onSurfaceVariant = Color(0xFFC3C7CA), outline = Color(0xFF8D9194), outlineVariant = Color(0xFF43474A),
        surfaceContainerLowest = Color(0xFF101213), surfaceContainerLow = Color(0xFF1C1F21), surfaceContainer = Color(0xFF202426), surfaceContainerHigh = Color(0xFF2A2E31), surfaceContainerHighest = Color(0xFF35393C),
    ) else lightColorScheme(
        primary = Color(0xFF7D5700), onPrimary = Color.White, primaryContainer = Color(0xFFFFDEAC), onPrimaryContainer = Color(0xFF281900),
        secondary = Color(0xFF50606E), onSecondary = Color.White, secondaryContainer = Color(0xFFD3E5F5), onSecondaryContainer = Color(0xFF0C1D29),
        tertiary = Color(0xFF36693E), onTertiary = Color.White, tertiaryContainer = Color(0xFFB8F1B9), onTertiaryContainer = Color(0xFF002109),
        background = Color(0xFFF8F8F6), onBackground = Color(0xFF1A1C1E), surface = Color(0xFFF8F8F6), onSurface = Color(0xFF1A1C1E),
        surfaceVariant = Color(0xFFDFE3E7), onSurfaceVariant = Color(0xFF43474A), outline = Color(0xFF73777A), outlineVariant = Color(0xFFC3C7CA),
        surfaceContainerLowest = Color.White, surfaceContainerLow = Color(0xFFF2F2F0), surfaceContainer = Color(0xFFECECEA), surfaceContainerHigh = Color(0xFFE6E6E4), surfaceContainerHighest = Color(0xFFE0E0DE),
    ), content = content)

val lcdLight = 0xFFB4C4A8.toInt()
private const val LCD_DARK = 0xFF1C241C.toInt()

/** The display of the brick. It is asked for only while somebody looks at it. */
@Composable
fun rememberScreen(link: Link?, interval: Int): Bitmap? {
    var picture by remember { mutableStateOf<Bitmap?>(null) }
    LaunchedEffect(link, interval) {
        picture = null
        link?.follow("mirror", interval.toString())?.catch { }?.collect { data ->
            if (data.size != 23 * 128) return@collect
            val pixels = IntArray(178 * 128) { i ->
                val x = i % 178
                if (data[23 * (i / 178) + x / 8].toInt() and (0x80 shr (x % 8)) != 0) LCD_DARK else lcdLight
            }
            picture = Bitmap.createBitmap(pixels, 178, 128, Bitmap.Config.ARGB_8888)
        }
    }
    return picture
}

@Composable
fun Section(title: String, content: @Composable ColumnScope.() -> Unit) = Column(Modifier.fillMaxWidth(), Arrangement.spacedBy(6.dp)) {
    Text(title, style = MaterialTheme.typography.labelLarge, color = MaterialTheme.colorScheme.primary, fontWeight = FontWeight.SemiBold)
    content()
}

@Composable
fun Check(text: String, value: Boolean, hint: String = "", change: (Boolean) -> Unit) =
    Row(Modifier.fillMaxWidth().toggleable(value, role = Role.Switch, onValueChange = change).padding(vertical = 6.dp), verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f).padding(end = 12.dp)) {
            Text(text)
            if (hint.isNotEmpty()) Text(hint, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
        Switch(value, null)
    }

@Composable
fun Amount(text: String, value: Float, range: ClosedFloatingPointRange<Float>, shown: String, steps: Int = 0, change: (Float) -> Unit) = Column(Modifier.fillMaxWidth()) {
    Row(Modifier.fillMaxWidth(), Arrangement.SpaceBetween) {
        Text(text)
        Text(shown, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    Slider(value.coerceIn(range), change, valueRange = range, steps = steps)
}

@Composable
fun <T> Choice(all: List<Pair<T, String>>, value: T, change: (T) -> Unit) = SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth()) {
    all.forEachIndexed { i, (v, text) ->
        SegmentedButton(v == value, { change(v) }, SegmentedButtonDefaults.itemShape(i, all.size), icon = {}) { Text(text, maxLines = 1) }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun <T> Pick(label: String, all: List<Pair<T, String>>, value: T, modifier: Modifier = Modifier, change: (T) -> Unit) {
    var open by remember { mutableStateOf(false) }
    ExposedDropdownMenuBox(open, { open = it }, modifier) {
        OutlinedTextField(all.find { it.first == value }?.second ?: "", {}, Modifier.fillMaxWidth().menuAnchor(ExposedDropdownMenuAnchorType.PrimaryNotEditable),
            readOnly = true, singleLine = true, label = { Text(label) }, trailingIcon = { ExposedDropdownMenuDefaults.TrailingIcon(open) })
        DropdownMenu(open, { open = false }) {
            for ((v, text) in all) DropdownMenuItem({ Text(text) }, { change(v); open = false })
        }
    }
}

@Composable
fun Field(label: String, value: String, modifier: Modifier = Modifier, single: Boolean = true, change: (String) -> Unit) {
    var text by remember(label) { mutableStateOf(value) }
    OutlinedTextField(text, { text = it; change(it) }, modifier.fillMaxWidth(), singleLine = single, label = { Text(label) })
}

@Composable
fun NumberField(label: String, value: Int, modifier: Modifier = Modifier, change: (Int) -> Unit) {
    var text by remember(label) { mutableStateOf(value.toString()) }
    OutlinedTextField(text, { new ->
        text = new.filterIndexed { i, c -> c.isDigit() || (i == 0 && c == '-') }.take(6)
        text.toIntOrNull()?.let(change)
    }, modifier.fillMaxWidth(), singleLine = true, label = { Text(label) },
        keyboardOptions = androidx.compose.foundation.text.KeyboardOptions(keyboardType = androidx.compose.ui.text.input.KeyboardType.Number))
}

@Composable
fun Confirm(title: String, text: String, yes: String, close: () -> Unit, act: () -> Unit) = AlertDialog(close, title = { Text(title) }, text = { Text(text) },
    confirmButton = { TextButton({ close(); act() }) { Text(yes) } }, dismissButton = { TextButton(close) { Text(stringResource(R.string.cancel)) } })

@Composable
fun Ask(title: String, value: String, label: String, close: () -> Unit, act: (String) -> Unit) {
    var text by remember { mutableStateOf(value) }
    AlertDialog(close, title = { Text(title) }, text = { OutlinedTextField(text, { text = it }, singleLine = true, label = { Text(label) }) },
        confirmButton = { TextButton({ close(); act(text.trim()) }, enabled = text.isNotBlank()) { Text(stringResource(R.string.ok)) } },
        dismissButton = { TextButton(close) { Text(stringResource(R.string.cancel)) } })
}
