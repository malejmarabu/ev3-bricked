@file:Suppress("DEPRECATION")

package dev.bricked.ev3.ui

import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Bluetooth
import androidx.compose.material.icons.rounded.Code
import androidx.compose.material.icons.rounded.MoreHoriz
import androidx.compose.material.icons.rounded.SportsEsports
import androidx.compose.material.icons.rounded.VideogameAsset
import androidx.compose.material.icons.rounded.Wifi
import androidx.compose.material3.AssistChip
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.ListItem
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.OutlinedButton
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
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import dev.bricked.ev3.App
import dev.bricked.ev3.R
import dev.bricked.ev3.Session
import dev.bricked.ev3.link.Address
import dev.bricked.ev3.link.Found

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun Main(app: App) {
    var tab by rememberSaveable { mutableIntStateOf(0) }
    var driving by rememberSaveable { mutableStateOf<String?>(null) }
    var editing by rememberSaveable { mutableStateOf(false) }
    var file by rememberSaveable { mutableStateOf<String?>(null) }
    var terminal by rememberSaveable { mutableStateOf(false) }
    var choosing by rememberSaveable { mutableStateOf(false) }
    val state by app.session.state.collectAsState()
    val snack = remember { SnackbarHostState() }
    LaunchedEffect(Unit) { app.session.messages.collect { snack.currentSnackbarData?.dismiss(); snack.showSnackbar(it, withDismissAction = true) } }

    val vehicles by app.garage.vehicles.collectAsState()
    val vehicle = vehicles.find { it.id == driving }
    if (vehicle != null) {
        DriveScreen(app, vehicle, editing, snack) { driving = null }
        return
    }
    if (file != null) return EditorScreen(app, file!!, snack) { file = null }
    if (terminal) return TerminalScreen(app) { terminal = false }

    BackHandler(tab != 0) { tab = 0 }
    Scaffold(
        topBar = {
            TopAppBar(title = { Text(stringResource(listOf(R.string.tab_drive, R.string.tab_brick, R.string.tab_programs, R.string.tab_more)[tab])) },
                actions = { Connection(state) { choosing = true } })
        },
        bottomBar = {
            NavigationBar {
                listOf(Icons.Rounded.SportsEsports to R.string.tab_drive, Icons.Rounded.VideogameAsset to R.string.tab_brick, Icons.Rounded.Code to R.string.tab_programs, Icons.Rounded.MoreHoriz to R.string.tab_more)
                    .forEachIndexed { i, (icon, name) -> NavigationBarItem(tab == i, { tab = i }, { Icon(icon, null) }, label = { Text(stringResource(name)) }) }
            }
        },
        snackbarHost = { SnackbarHost(snack) },
    ) { space ->
        Box(Modifier.padding(space)) {
            when (tab) {
                0 -> GarageScreen(app) { id, edit -> driving = id; editing = edit }
                1 -> BrickScreen(app) { choosing = true }
                2 -> FilesScreen(app, { choosing = true }) { file = it }
                else -> MoreScreen(app, { choosing = true }) { terminal = true }
            }
        }
    }
    if (choosing) ConnectSheet(app) { choosing = false }
}

@Composable
private fun Connection(state: Session.State, open: () -> Unit) = AssistChip(open, {
    Text(when (state) {
        is Session.State.On -> state.found.name
        is Session.State.Connecting -> state.name
        is Session.State.Off -> stringResource(R.string.connect)
    }, maxLines = 1)
}, Modifier.padding(end = 12.dp).heightIn(min = 40.dp), leadingIcon = {
    when (state) {
        is Session.State.Connecting -> CircularProgressIndicator(Modifier.size(16.dp), strokeWidth = 2.dp)
        is Session.State.On -> Icon(if (state.found.address is Address.Bluetooth) Icons.Rounded.Bluetooth else Icons.Rounded.Wifi, null, Modifier.size(18.dp), MaterialTheme.colorScheme.tertiary)
        else -> Icon(Icons.Rounded.Bluetooth, null, Modifier.size(18.dp))
    }
})

/** Instead of a screen that needs a brick */
@Composable
fun NotConnected(app: App, choose: () -> Unit) {
    val state by app.session.state.collectAsState()
    Column(Modifier.fillMaxWidth().padding(32.dp), Arrangement.spacedBy(16.dp), Alignment.CenterHorizontally) {
        val s = state
        if (s is Session.State.Connecting) {
            CircularProgressIndicator()
            Text(stringResource(if (s.again) R.string.connecting_again else R.string.connecting, s.name))
        } else {
            Text(stringResource(R.string.not_connected), style = MaterialTheme.typography.titleMedium)
            Button(choose) { Text(stringResource(R.string.connect_brick)) }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun ConnectSheet(app: App, close: () -> Unit) = ModalBottomSheet(close) {
    val finder = app.finder
    val state by app.session.state.collectAsState()
    var allowed by remember { mutableStateOf(finder.allowed()) }
    var refresh by remember { mutableIntStateOf(0) }
    var scanning by remember { mutableStateOf(false) }
    var typing by remember { mutableStateOf(false) }
    val near = remember { mutableStateListOf<Found>() }
    val network = remember { mutableStateListOf<Found>() }
    val ask = rememberLauncherForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) { allowed = finder.allowed(); refresh++ }
    val turnOn = rememberLauncherForActivityResult(ActivityResultContracts.StartActivityForResult()) { refresh++ }
    val paired = remember(allowed, refresh, state) { finder.paired() }
    LaunchedEffect(refresh) { finder.network().let { network.clear(); network.addAll(it) } }
    LaunchedEffect(scanning) {
        if (!scanning) return@LaunchedEffect
        near.clear()
        kotlinx.coroutines.withTimeoutOrNull(13_000) { finder.scan().collect { f -> near.removeAll { it.address == f.address }; if (!f.paired) near.add(f) } }
        scanning = false
    }
    var chosen by remember { mutableStateOf(false) }
    val connect = { f: Found -> scanning = false; chosen = true; app.session.connect(f) }
    LaunchedEffect(state) { if (chosen && state is Session.State.On) close() }

    Column(Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 20.dp).padding(bottom = 24.dp), Arrangement.spacedBy(10.dp)) {
        when (val s = state) {
            is Session.State.On -> Row(verticalAlignment = Alignment.CenterVertically) {
                Text(stringResource(R.string.connected_to, s.found.name), Modifier.weight(1f), style = MaterialTheme.typography.titleMedium)
                TextButton({ app.session.disconnect() }) { Text(stringResource(R.string.disconnect)) }
            }
            is Session.State.Connecting -> Row(verticalAlignment = Alignment.CenterVertically) {
                CircularProgressIndicator(Modifier.size(20.dp), strokeWidth = 2.dp)
                Spacer(Modifier.width(12.dp))
                Column(Modifier.weight(1f)) {
                    Text(stringResource(if (s.again) R.string.connecting_again else R.string.connecting, s.name))
                    Text(stringResource(R.string.confirm_on_brick), style = MaterialTheme.typography.bodySmall)
                }
                TextButton({ app.session.disconnect() }) { Text(stringResource(R.string.cancel)) }
            }
            is Session.State.Off -> {
                Text(stringResource(R.string.connect_brick), style = MaterialTheme.typography.titleMedium)
                s.problem?.let { Text(it, color = MaterialTheme.colorScheme.error) }
            }
        }
        HorizontalDivider()
        Section(stringResource(R.string.bluetooth)) {
            when {
                !finder.hasBluetooth -> Text(stringResource(R.string.no_bluetooth))
                !allowed -> {
                    Text(stringResource(R.string.bluetooth_permission))
                    Button({ ask.launch(finder.permissions) }) { Text(stringResource(R.string.allow_bluetooth)) }
                }
                !finder.bluetoothOn -> Button({ turnOn.launch(android.content.Intent(android.bluetooth.BluetoothAdapter.ACTION_REQUEST_ENABLE)) }) { Text(stringResource(R.string.bluetooth_on)) }
                else -> {
                    for (f in paired) Brick(f, stringResource(R.string.paired)) { connect(f) }
                    for (f in near) Brick(f, stringResource(R.string.will_pair)) { connect(f) }
                    if (paired.isEmpty() && near.isEmpty() && !scanning) Text(stringResource(R.string.no_bricks), style = MaterialTheme.typography.bodySmall)
                    OutlinedButton({ scanning = !scanning }) {
                        if (scanning) CircularProgressIndicator(Modifier.padding(end = 8.dp).size(16.dp), strokeWidth = 2.dp)
                        Text(stringResource(if (scanning) R.string.searching else R.string.search))
                    }
                }
            }
        }
        Section(stringResource(R.string.network)) {
            for (f in network) Brick(f, f.address.text) { connect(f) }
            Text(stringResource(R.string.wifi_hint), style = MaterialTheme.typography.bodySmall)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedButton({ refresh++ }) { Text(stringResource(R.string.search)) }
                TextButton({ typing = true }) { Text(stringResource(R.string.type_address)) }
            }
        }
    }
    if (typing) Ask(stringResource(R.string.type_address), "", stringResource(R.string.address), { typing = false }) { text ->
        Address.parse(text)?.let { connect(Found(text, it)) } ?: app.session.say(app.getString(R.string.wrong_address))
    }
}

@Composable
private fun Brick(f: Found, hint: String, open: () -> Unit) = ListItem({ Text(f.name) }, Modifier.clickable(onClick = open), supportingContent = { Text(hint) },
    leadingContent = { Icon(if (f.address is Address.Bluetooth) Icons.Rounded.Bluetooth else Icons.Rounded.Wifi, null) },
    colors = androidx.compose.material3.ListItemDefaults.colors(containerColor = androidx.compose.ui.graphics.Color.Transparent))
