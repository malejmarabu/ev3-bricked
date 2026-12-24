@file:Suppress("DEPRECATION")

package dev.bricked.ev3.ui

import android.net.Uri
import android.provider.OpenableColumns
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.InsertDriveFile
import androidx.compose.material.icons.automirrored.rounded.Send
import androidx.compose.material.icons.rounded.Add
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.Folder
import androidx.compose.material.icons.rounded.MoreVert
import androidx.compose.material.icons.rounded.PlayArrow
import androidx.compose.material3.Button
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.FloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.ListItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import dev.bricked.ev3.App
import dev.bricked.ev3.R
import dev.bricked.ev3.Run
import dev.bricked.ev3.Session
import dev.bricked.ev3.link.unquote
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

private data class Entry(val name: String, val folder: Boolean, val executable: Boolean, val size: Long)

private val programs = listOf(".py", ".sh", ".jar")
private val texts = listOf(".py", ".sh", ".txt", ".json", ".md", ".csv", ".conf", ".ini", ".log")

private val HELLO = """
    |#!/usr/bin/python3
    |from ev3core import *
    |
    |Display.text(10, 10, "Hello from the phone!")
    |Display.update()
    |Sound.beep()
    |print("Battery:", Battery.percentage(), "%")
    |""".trimMargin()

private val LISTEN = """
    |#!/usr/bin/python3
    |# Gets what a button of the vehicle or the field under the output sends.
    |import sys
    |from ev3core import *
    |
    |print("Send me something")
    |for line in sys.stdin:
    |    text = line.strip()
    |    Display.clear()
    |    Display.text(10, 50, text)
    |    Display.update()
    |    print("got", text)
    |""".trimMargin()

@Composable
fun FilesScreen(app: App, choose: () -> Unit, edit: (String) -> Unit) {
    val session = app.session
    val state by session.state.collectAsState()
    val run by session.run.collectAsState()
    val link = (state as? Session.State.On)?.link ?: return NotConnected(app, choose)
    var folder by rememberSaveable { mutableStateOf("") }
    var refresh by remember { mutableIntStateOf(0) }
    var all by remember { mutableStateOf<List<Entry>?>(null) }
    var menu by remember { mutableStateOf(false) }
    var naming by remember { mutableStateOf<String?>(null) } // hello, listen, folder
    var renaming by remember { mutableStateOf<Entry?>(null) }
    var removing by remember { mutableStateOf<Entry?>(null) }
    var progress by remember { mutableStateOf<Float?>(null) }
    var saving by remember { mutableStateOf<String?>(null) }
    fun path(name: String) = if (folder.isEmpty()) name else "$folder/$name"

    LaunchedEffect(link, folder, refresh) {
        runCatching {
            link.request("list", folder).decodeToString().lines().filter { it.isNotEmpty() }.map { line ->
                val w = line.split("\t")
                Entry(unquote(w[3]), w[0] == "d", w[0] == "x", w[1].toLong())
            }.sortedWith(compareBy({ !it.folder }, { it.name.lowercase() }))
        }.onSuccess { all = it }.onFailure { if (folder.isNotEmpty()) folder = "" }
    }
    fun change(what: suspend (dev.bricked.ev3.link.Link) -> Unit) = session.with {
        try { what(it) } finally { refresh++ }
    }
    val upload = rememberLauncherForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris ->
        if (uris.isNotEmpty()) change { l ->
            try {
                for (uri in uris) {
                    val (name, size) = describe(app, uri)
                    withContext(Dispatchers.IO) { app.contentResolver.openInputStream(uri) }?.use { from ->
                        l.upload(path(name), '.' !in name || programs.any(name::endsWith), from) { done -> progress = if (size > 0) done.toFloat() / size else 0f }
                    }
                }
            } finally {
                progress = null
            }
        }
    }
    val download = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/octet-stream")) { uri ->
        val from = saving
        if (uri != null && from != null) session.with { l ->
            val data = l.request("get", from)
            withContext(Dispatchers.IO) { app.contentResolver.openOutputStream(uri)?.use { it.write(data) } }
        }
    }

    BackHandler(folder.isNotEmpty()) { folder = folder.substringBeforeLast('/', "") }
    Column(Modifier.fillMaxSize()) {
        if (folder.isNotEmpty()) ListItem({ Text("/$folder") }, Modifier.clickable { folder = folder.substringBeforeLast('/', "") }, leadingContent = { Text("\u2190") })
        progress?.let { LinearProgressIndicator({ it }, Modifier.fillMaxWidth()) }
        Box(Modifier.weight(1f)) {
            LazyColumn(contentPadding = PaddingValues(bottom = 88.dp)) {
                if (all?.isEmpty() == true) item { Text(stringResource(R.string.no_files), Modifier.padding(24.dp), MaterialTheme.colorScheme.onSurfaceVariant) }
                items(all.orEmpty(), { it.name }) { e ->
                    val runs = !e.folder && (e.executable || programs.any(e.name::endsWith))
                    var more by remember { mutableStateOf(false) }
                    ListItem({ Text(e.name) }, Modifier.clickable {
                        when {
                            e.folder -> folder = path(e.name)
                            texts.any(e.name::endsWith) -> edit(path(e.name))
                            else -> more = true
                        }
                    }, supportingContent = if (e.folder) null else { { Text(size(e.size)) } },
                        leadingContent = { Icon(if (e.folder) Icons.Rounded.Folder else Icons.AutoMirrored.Rounded.InsertDriveFile, null) },
                        trailingContent = {
                            Row {
                                if (runs) IconButton({ session.start(path(e.name)) }) { Icon(Icons.Rounded.PlayArrow, stringResource(R.string.run), tint = MaterialTheme.colorScheme.tertiary) }
                                Box {
                                    IconButton({ more = true }) { Icon(Icons.Rounded.MoreVert, stringResource(R.string.more)) }
                                    DropdownMenu(more, { more = false }) {
                                        if (!e.folder && e.size < 512 * 1024) DropdownMenuItem({ Text(stringResource(R.string.edit)) }, { more = false; edit(path(e.name)) })
                                        if (e.name.endsWith(".wav") || e.name.endsWith(".rsf")) DropdownMenuItem({ Text(stringResource(R.string.act_play)) }, { more = false; session.with { it.request("play", path(e.name)) } })
                                        if (!e.folder) DropdownMenuItem({ Text(stringResource(R.string.download)) }, { more = false; saving = path(e.name); download.launch(e.name) })
                                        DropdownMenuItem({ Text(stringResource(R.string.rename)) }, { more = false; renaming = e })
                                        DropdownMenuItem({ Text(stringResource(R.string.delete)) }, { more = false; removing = e })
                                    }
                                }
                            }
                        })
                }
            }
            Box(Modifier.align(Alignment.BottomEnd).padding(16.dp)) {
                FloatingActionButton({ menu = true }) { Icon(Icons.Rounded.Add, stringResource(R.string.add)) }
                DropdownMenu(menu, { menu = false }) {
                    DropdownMenuItem({ Text(stringResource(R.string.new_hello)) }, { menu = false; naming = "hello" })
                    DropdownMenuItem({ Text(stringResource(R.string.new_listen)) }, { menu = false; naming = "listen" })
                    DropdownMenuItem({ Text(stringResource(R.string.upload)) }, { menu = false; upload.launch(arrayOf("*/*")) })
                    DropdownMenuItem({ Text(stringResource(R.string.new_folder)) }, { menu = false; naming = "folder" })
                }
            }
        }
        run?.let { Output(app, it) }
    }
    naming?.let { what ->
        Ask(stringResource(if (what == "folder") R.string.new_folder else R.string.new_program), if (what == "folder") "" else "$what.py", stringResource(R.string.name), { naming = null }) { text ->
            val name = text.replace('/', '-')
            if (what == "folder") change { it.request("mkdir", path(name)) }
            else {
                val file = if (name.endsWith(".py")) name else "$name.py"
                if (all.orEmpty().any { it.name == file }) session.say(app.getString(R.string.exists, file))
                else change {
                    it.upload(path(file), true, (if (what == "hello") HELLO else LISTEN).byteInputStream()) {}
                    edit(path(file))
                }
            }
        }
    }
    renaming?.let { e -> Ask(stringResource(R.string.rename), e.name, stringResource(R.string.name), { renaming = null }) { new ->
        if (all.orEmpty().any { it.name == new }) session.say(app.getString(R.string.exists, new)) else change { it.request("move", path(e.name), path(new.replace('/', '-'))) }
    } }
    removing?.let { e -> Confirm(stringResource(R.string.delete), stringResource(R.string.delete_question, e.name), stringResource(R.string.delete), { removing = null }) { change { it.request("remove", path(e.name)) } } }
}

private fun size(bytes: Long) = if (bytes < 10_000) "$bytes B" else if (bytes < 10_000_000) "${bytes / 1000} kB" else "${bytes / 1_000_000} MB"

private fun describe(app: App, uri: Uri): Pair<String, Long> {
    app.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE), null, null, null)?.use {
        if (it.moveToFirst()) return (it.getString(0) ?: "file").replace('/', '-') to (if (it.isNull(1)) 0L else it.getLong(1))
    }
    return "file" to 0L
}

/** What the program writes and a field for its input */
@Composable
fun Output(app: App, run: Run) = Surface(color = MaterialTheme.colorScheme.surfaceContainerHigh) {
    val text by run.output.collectAsState()
    val code by run.code.collectAsState()
    val scroll = rememberScrollState()
    var input by remember { mutableStateOf("") }
    LaunchedEffect(text) { scroll.scrollTo(scroll.maxValue) }
    Column(Modifier.fillMaxWidth().padding(12.dp), Arrangement.spacedBy(6.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(code?.let { stringResource(R.string.ended, run.name, it) } ?: stringResource(R.string.runs, run.name), Modifier.weight(1f), style = MaterialTheme.typography.labelLarge)
            if (code == null) Button({ app.session.stop() }) { Text(stringResource(R.string.stop)) }
            else IconButton({ app.session.run.value = null }) { Icon(Icons.Rounded.Close, stringResource(R.string.close)) }
        }
        SelectionContainer { Text(text, Modifier.fillMaxWidth().heightIn(max = 200.dp).verticalScroll(scroll), fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall) }
        if (code == null) OutlinedTextField(input, { input = it }, Modifier.fillMaxWidth(), singleLine = true, placeholder = { Text(stringResource(R.string.send_to_program)) },
            trailingIcon = { IconButton({ app.session.send(input); input = "" }) { Icon(Icons.AutoMirrored.Rounded.Send, stringResource(R.string.send)) } },
            keyboardOptions = androidx.compose.foundation.text.KeyboardOptions(imeAction = androidx.compose.ui.text.input.ImeAction.Send),
            keyboardActions = androidx.compose.foundation.text.KeyboardActions(onSend = { app.session.send(input); input = "" }))
    }
}
