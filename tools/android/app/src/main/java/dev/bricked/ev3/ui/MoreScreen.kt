@file:Suppress("DEPRECATION")

package dev.bricked.ev3.ui

import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.automirrored.rounded.Send
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.ListItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import dev.bricked.ev3.App
import dev.bricked.ev3.R
import dev.bricked.ev3.Session
import dev.bricked.ev3.Utf8
import dev.bricked.ev3.link.Stream
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.withContext
import org.json.JSONObject

@Composable
fun MoreScreen(app: App, choose: () -> Unit, terminal: () -> Unit) {
    val session = app.session
    val state by session.state.collectAsState()
    val link = (state as? Session.State.On)?.link ?: return NotConnected(app, choose)
    var info by remember { mutableStateOf<JSONObject?>(null) }
    var question by remember { mutableStateOf<String?>(null) }
    var renaming by remember { mutableStateOf(false) }
    var logs by remember { mutableStateOf<String?>(null) }
    LaunchedEffect(link) { runCatching { info = JSONObject(link.request("info").decodeToString()) } }
    val picture = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("image/png")) { uri ->
        if (uri != null) session.with { l ->
            val data = l.follow("mirror", "50").first()
            withContext(Dispatchers.IO) { app.contentResolver.openOutputStream(uri)?.use { png(data, it) } }
        }
    }

    Column(Modifier.verticalScroll(rememberScrollState())) {
        info?.let { i ->
            ListItem({ Text(i.optString("name")) }, supportingContent = {
                Text(listOf(i.optString("model"), "Bricked OS ${i.optString("os").ifEmpty { "?" }}, Linux ${i.optString("kernel")}", i.optString("addresses").replace(" ", "\n"),
                    stringResource(R.string.free, i.optLong("free") / 1_000_000), i.optString("serial")).filter { it.isNotBlank() }.joinToString("\n"))
            })
            HorizontalDivider()
        }
        Item(R.string.terminal, R.string.terminal_hint, terminal)
        Item(R.string.save_picture, R.string.save_picture_hint) { picture.launch("ev3.png") }
        Item(R.string.logs, R.string.logs_hint) { session.with { l -> logs = l.shell("for f in /run/ev3/*.log; do echo \"== ${'$'}f\"; tail -n 60 ${'$'}f; done; echo == kernel; dmesg | tail -n 80").second } }
        Item(R.string.rename_brick, R.string.rename_brick_hint) { renaming = true }
        HorizontalDivider()
        Item(R.string.restart, null) { question = "reboot" }
        Item(R.string.switch_off, null) { question = "off" }
        Text("EV3 Bricked ${app.packageManager.getPackageInfo(app.packageName, 0).versionName}\n" + stringResource(R.string.about), Modifier.padding(16.dp), MaterialTheme.colorScheme.onSurfaceVariant, style = MaterialTheme.typography.bodySmall)
    }
    question?.let { what ->
        val title = stringResource(if (what == "off") R.string.switch_off else R.string.restart)
        Confirm(title, stringResource(R.string.power_question), title, { question = null }) {
            session.with {
                it.request("power", what)
                if (what == "off") session.disconnect()
            }
        }
    }
    if (renaming) Ask(stringResource(R.string.rename_brick), info?.optString("name") ?: "", stringResource(R.string.name), { renaming = false }) { name ->
        session.with { l ->
            val quoted = "'" + name.replace("'", "'\\''") + "'"
            val (code, text) = l.shell("ev3net host name $quoted && ev3net bt name $quoted")
            if (code != 0) session.say(text.trim()) else info = JSONObject(l.request("info").decodeToString())
        }
    }
    logs?.let { text ->
        AlertDialog({ logs = null }, confirmButton = { TextButton({ logs = null }) { Text(stringResource(R.string.close)) } }, title = { Text(stringResource(R.string.logs)) }, text = {
            SelectionContainer { Text(text, Modifier.verticalScroll(rememberScrollState()).horizontalScroll(rememberScrollState()), fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall) }
        })
    }
}

@Composable
private fun Item(name: Int, hint: Int?, act: () -> Unit) = ListItem({ Text(stringResource(name)) }, Modifier.clickable(onClick = act), supportingContent = hint?.let { { Text(stringResource(it)) } })

private fun png(data: ByteArray, to: java.io.OutputStream) {
    val big = 4
    val b = android.graphics.Bitmap.createBitmap(178 * big, 128 * big, android.graphics.Bitmap.Config.ARGB_8888)
    for (y in 0 until 128 * big) for (x in 0 until 178 * big) {
        val dark = data[23 * (y / big) + x / big / 8].toInt() and (0x80 shr (x / big % 8)) != 0
        b.setPixel(x, y, if (dark) android.graphics.Color.BLACK else android.graphics.Color.WHITE)
    }
    b.compress(android.graphics.Bitmap.CompressFormat.PNG, 100, to)
}

private val codes = Regex("\u001B(\\[[0-9;?]*[ -/]*[@-~]|\\][^\u0007]*\u0007|[()][A-Z0-9]|[=>])")

/** Lines of text without colors, good for commands but not for programs that draw */
private class Lines {
    private var text = ""
    private var rest = ""

    fun add(part: String): String {
        var all = rest + part
        val cut = all.lastIndexOf('\u001B').takeIf { it >= 0 && all.length - it < 24 && codes.matchAt(all, it) == null } ?: all.length
        rest = all.substring(cut)
        all = all.substring(0, cut)
        if (Regex("\u001B\\[[23]?J").containsMatchIn(all)) { // clear
            text = ""
            all = all.substringAfterLast("J")
        }
        val out = StringBuilder(text)
        for (c in all.replace(codes, "").replace("\r\n", "\n")) when (c) {
            '\b' -> if (out.isNotEmpty() && out.last() != '\n') out.setLength(out.length - 1)
            '\r' -> out.setLength(out.lastIndexOf("\n") + 1)
            '\u0007' -> {}
            else -> out.append(c)
        }
        text = out.toString().takeLast(40_000)
        return text
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun TerminalScreen(app: App, back: () -> Unit) {
    val state by app.session.state.collectAsState()
    val link = (state as? Session.State.On)?.link
    var stream by remember { mutableStateOf<Stream?>(null) }
    var text by remember { mutableStateOf("") }
    var input by remember { mutableStateOf("") }
    val scroll = rememberScrollState()
    BackHandler(onBack = back)
    LaunchedEffect(link) {
        val l = link ?: return@LaunchedEffect
        val lines = Lines()
        val letters = Utf8()
        try {
            val s = withContext(Dispatchers.IO) { l.open("shell").also { it.send("stty cols 60 rows 30\n".toByteArray()) } }
            stream = s
            try {
                for (part in s.data) text = lines.add(letters.decode(part))
                back()
            } finally {
                stream = null
                if (!l.closed && s.result == null) Thread { runCatching { s.cancel() } }.start()
            }
        } catch (e: java.io.IOException) {
            text = lines.add("\n${e.message}\n")
        }
    }
    LaunchedEffect(text) { scroll.scrollTo(scroll.maxValue) }
    fun send(what: String) { stream?.let { s -> app.session.with { withContext(Dispatchers.IO) { s.send(what.toByteArray()) } } } }
    val enter = { send(input + "\n"); input = "" }
    Scaffold(topBar = { TopAppBar({ Text(stringResource(R.string.terminal)) }, navigationIcon = { IconButton(back) { Icon(Icons.AutoMirrored.Rounded.ArrowBack, stringResource(R.string.back)) } }) }) { space ->
        Column(Modifier.padding(space).consumeWindowInsets(space).imePadding().fillMaxSize().padding(horizontal = 12.dp)) {
            SelectionContainer(Modifier.weight(1f)) { Text(text, Modifier.fillMaxSize().verticalScroll(scroll), fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall) }
            Row(Modifier.horizontalScroll(rememberScrollState())) {
                for ((name, key) in listOf("Ctrl+C" to "\u0003", "Ctrl+D" to "\u0004", "Tab" to input + "\t", "\u2191" to "\u001B[A", "\u2193" to "\u001B[B")) TextButton({ if (name == "Tab") input = ""; send(key) }) { Text(name) }
            }
            OutlinedTextField(input, { input = it }, Modifier.fillMaxWidth().padding(bottom = 8.dp), singleLine = true, enabled = stream != null, placeholder = { Text(stringResource(R.string.command)) },
                trailingIcon = { IconButton(enter) { Icon(Icons.AutoMirrored.Rounded.Send, stringResource(R.string.send)) } },
                keyboardOptions = KeyboardOptions(KeyboardCapitalization.None, autoCorrectEnabled = false, keyboardType = KeyboardType.Ascii, imeAction = ImeAction.Send), keyboardActions = KeyboardActions(onSend = { enter() }))
        }
    }
}
