@file:Suppress("DEPRECATION")

package dev.bricked.ev3.ui

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material.icons.rounded.Save
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.SpanStyle
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.OffsetMapping
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.text.input.TransformedText
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import dev.bricked.ev3.App
import dev.bricked.ev3.R

private val python = Regex("(?<c>#[^\\n]*)|(?<s>\"\"\"[\\s\\S]*?\"\"\"|\"(?:\\\\.|[^\"\\\\\\n])*\"|'(?:\\\\.|[^'\\\\\\n])*')|" +
    "\\b(?<k>and|as|assert|async|await|break|class|continue|def|del|elif|else|except|False|finally|for|from|global|if|import|in|is|lambda|None|nonlocal|not|or|pass|raise|return|True|try|while|with|yield)\\b|\\b(?<n>\\d[\\w.]*)")

private class Colors(val comment: Color, val string: Color, val keyword: Color, val number: Color) : VisualTransformation {
    override fun filter(text: AnnotatedString): TransformedText {
        if (text.length > 60_000) return TransformedText(text, OffsetMapping.Identity)
        val out = AnnotatedString.Builder(text)
        for (m in python.findAll(text.text)) {
            val color = if (m.groups[1] != null) comment else if (m.groups[2] != null) string else if (m.groups[3] != null) keyword else number
            out.addStyle(SpanStyle(color), m.range.first, m.range.last + 1)
        }
        return TransformedText(out.toAnnotatedString(), OffsetMapping.Identity)
    }
}

/** A new line starts under the one before, after a colon further right. */
private fun indented(old: TextFieldValue, new: TextFieldValue): TextFieldValue {
    val at = new.selection.start
    if (new.text.length != old.text.length + 1 || at == 0 || new.text[at - 1] != '\n') return new
    val line = new.text.substring(new.text.lastIndexOf('\n', at - 2).let { if (at < 2) 0 else it + 1 }, at - 1)
    val space = line.takeWhile { it == ' ' } + if (line.trimEnd().endsWith(':')) "    " else ""
    return if (space.isEmpty()) new else TextFieldValue(new.text.substring(0, at) + space + new.text.substring(at), TextRange(at + space.length))
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun EditorScreen(app: App, path: String, snack: SnackbarHostState, back: () -> Unit) {
    var saved by rememberSaveable { mutableStateOf<String?>(null) }
    var value by rememberSaveable(stateSaver = TextFieldValue.Saver) { mutableStateOf(TextFieldValue()) }
    var leaving by remember { mutableStateOf(false) }
    val run by app.session.run.collectAsState()
    val changed = saved != null && saved != value.text
    LaunchedEffect(path) {
        if (saved != null) return@LaunchedEffect
        val link = app.session.link ?: return@LaunchedEffect back()
        runCatching { link.request("get", path) }.onSuccess { data ->
            val text = data.decodeToString()
            if ('\u0000' in text || '\uFFFD' in text) { // saving would damage it
                app.session.say(app.getString(R.string.not_text))
                back()
            } else {
                value = TextFieldValue(text)
                saved = text
            }
        }.onFailure {
            app.session.say(it.message ?: "")
            back()
        }
    }
    fun save(then: () -> Unit = {}) {
        val text = value.text
        app.session.with {
            it.upload(path, path.endsWith(".py") || path.endsWith(".sh") || text.startsWith("#!"), text.byteInputStream()) {}
            saved = text
            then()
        }
    }
    val leave = { if (changed) leaving = true else back() }
    BackHandler(onBack = leave)
    Scaffold(topBar = {
        TopAppBar({ Text((if (changed) "\u2022 " else "") + path.substringAfterLast('/'), maxLines = 1) }, navigationIcon = { IconButton(leave) { Icon(Icons.AutoMirrored.Rounded.ArrowBack, stringResource(R.string.back)) } }, actions = {
            IconButton({ save() }, enabled = changed) { Icon(Icons.Rounded.Save, stringResource(R.string.save)) }
            if (path.endsWith(".py") || path.endsWith(".sh")) IconButton({ if (changed) save { app.session.start(path) } else app.session.start(path) }, enabled = saved != null) {
                Icon(Icons.Rounded.PlayArrow, stringResource(R.string.run), tint = MaterialTheme.colorScheme.tertiary)
            }
        })
    }, snackbarHost = { SnackbarHost(snack) }) { space ->
        Column(Modifier.padding(space).consumeWindowInsets(space).imePadding().fillMaxSize()) {
            if (saved == null) Box(Modifier.fillMaxSize(), Alignment.Center) { CircularProgressIndicator() }
            else {
                val style = TextStyle(MaterialTheme.colorScheme.onSurface, 14.sp, fontFamily = FontFamily.Monospace, lineHeight = 20.sp)
                val scheme = MaterialTheme.colorScheme
                val colors = remember(scheme) { Colors(scheme.outline, scheme.tertiary, scheme.primary, Color(0xFF539BF5)) }
                Row(Modifier.weight(1f).fillMaxWidth().verticalScroll(rememberScrollState()).padding(vertical = 8.dp)) {
                    Text((1..value.text.count { it == '\n' } + 1).joinToString("\n"), Modifier.padding(horizontal = 8.dp), style = style.copy(scheme.outline, textAlign = TextAlign.End))
                    BasicTextField(value, { value = indented(value, it) }, Modifier.weight(1f).horizontalScroll(rememberScrollState()).padding(end = 24.dp), textStyle = style, cursorBrush = SolidColor(scheme.primary),
                        visualTransformation = if (path.endsWith(".py")) colors else VisualTransformation.None,
                        keyboardOptions = KeyboardOptions(KeyboardCapitalization.None, autoCorrectEnabled = false, keyboardType = KeyboardType.Ascii))
                }
                Row(Modifier.fillMaxWidth().horizontalScroll(rememberScrollState())) {
                    for (s in listOf("    " to "\u21E5", "(" to "(", ")" to ")", ":" to ":", "\"" to "\"", "=" to "=", "[" to "[", "]" to "]", "_" to "_", "." to ".", "#" to "#")) TextButton({
                        val a = value.selection.min
                        value = TextFieldValue(value.text.replaceRange(a, value.selection.max, s.first), TextRange(a + s.first.length))
                    }) { Text(s.second, fontFamily = FontFamily.Monospace) }
                }
                run?.let { Output(app, it) }
            }
        }
    }
    if (leaving) Confirm(stringResource(R.string.not_saved), stringResource(R.string.not_saved_question), stringResource(R.string.leave), { leaving = false }, back)
}
