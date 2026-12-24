package dev.bricked.ev3.link

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothManager
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.os.Build
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.net.Socket
import java.util.UUID
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.channels.awaitClose
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.callbackFlow
import kotlinx.coroutines.withContext

/** Where a brick is */
sealed interface Address {
    val text: String

    data class Bluetooth(val mac: String) : Address {
        override val text get() = mac
    }

    /** port 0: 3017, which needs a key. A port that somebody has typed may give one. */
    data class Network(val host: String, val port: Int = 0) : Address {
        override val text get() = if (port == 0) host else "$host:$port"
    }

    companion object {
        fun parse(text: String): Address? {
            val t = text.trim()
            if (Regex("([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}").matches(t)) return Bluetooth(t.uppercase())
            val host = t.substringBefore(':')
            val port = if (':' in t) t.substringAfter(':').toIntOrNull()?.takeIf { it in 1..65535 } ?: return null else 0
            return if (host.isNotEmpty() && host.none { it.isWhitespace() || it == '/' }) Network(host, port) else null
        }
    }
}

data class Found(val name: String, val address: Address, val paired: Boolean = true)

/** Looks for bricks among the paired Bluetooth devices, around and in the network. */
class Finder(private val context: Context, private val keys: Keys) {
    private val adapter: BluetoothAdapter? get() = context.getSystemService(BluetoothManager::class.java)?.adapter

    val hasBluetooth get() = adapter != null
    val bluetoothOn get() = adapter?.isEnabled == true

    /** What the user must allow before Bluetooth can be used */
    val permissions: Array<String>
        get() = if (Build.VERSION.SDK_INT >= 31) arrayOf(Manifest.permission.BLUETOOTH_CONNECT, Manifest.permission.BLUETOOTH_SCAN)
        else arrayOf(Manifest.permission.ACCESS_FINE_LOCATION)

    fun allowed() = permissions.all { context.checkSelfPermission(it) == PackageManager.PERMISSION_GRANTED }
    private fun mayConnect() = Build.VERSION.SDK_INT < 31 || context.checkSelfPermission(Manifest.permission.BLUETOOTH_CONNECT) == PackageManager.PERMISSION_GRANTED

    private fun isBrick(name: String?, mac: String) = mac.startsWith("00:16:53") || name?.startsWith("EV3", true) == true

    @SuppressLint("MissingPermission")
    fun paired(): List<Found> {
        if (!mayConnect() || !bluetoothOn) return emptyList()
        return adapter?.bondedDevices.orEmpty().filter { isBrick(it.name, it.address) }.map { Found(it.name ?: "EV3", Address.Bluetooth(it.address)) }
    }

    /** Devices around, until nobody listens */
    @SuppressLint("MissingPermission")
    fun scan(): Flow<Found> = callbackFlow {
        val receiver = object : BroadcastReceiver() {
            override fun onReceive(c: Context, i: Intent) {
                @Suppress("DEPRECATION")
                val d = i.getParcelableExtra<BluetoothDevice>(BluetoothDevice.EXTRA_DEVICE) ?: return
                val name = i.getStringExtra(BluetoothDevice.EXTRA_NAME) ?: d.name
                if (isBrick(name, d.address)) trySend(Found(name ?: "EV3", Address.Bluetooth(d.address), d.bondState == BluetoothDevice.BOND_BONDED))
            }
        }
        val filter = IntentFilter(BluetoothDevice.ACTION_FOUND).apply { addAction(BluetoothDevice.ACTION_NAME_CHANGED) }
        if (Build.VERSION.SDK_INT >= 33) context.registerReceiver(receiver, filter, Context.RECEIVER_EXPORTED) else context.registerReceiver(receiver, filter)
        adapter?.startDiscovery()
        awaitClose {
            runCatching { adapter?.cancelDiscovery() }
            context.unregisterReceiver(receiver)
        }
    }

    /** Bricks that answer in the local network */
    suspend fun network(): List<Found> = withContext(Dispatchers.IO) {
        val found = LinkedHashMap<String, Found>()
        val sockets = mutableListOf<DatagramSocket>()
        try {
            val cards = runCatching { NetworkInterface.getNetworkInterfaces().toList() }.getOrDefault(emptyList())
            for (card in cards) for (a in card.interfaceAddresses) {
                val own = a.address as? Inet4Address ?: continue
                val all = a.broadcast ?: continue
                runCatching {
                    val s = DatagramSocket(InetSocketAddress(own, 0))
                    s.broadcast = true
                    s.soTimeout = 100
                    val text = "find * ${own.hostAddress} ${s.localPort} 1".toByteArray()
                    s.send(DatagramPacket(text, text.size, all, 3016))
                    sockets += s
                }
            }
            val end = System.nanoTime() + 1_200_000_000L
            while (sockets.isNotEmpty() && System.nanoTime() < end) for (s in sockets) {
                val p = DatagramPacket(ByteArray(512), 512)
                runCatching { s.receive(p) }.onSuccess {
                    val host = p.address.hostAddress ?: return@onSuccess
                    val name = String(p.data, 0, p.length).trim().substringBefore('\n').take(40).filter { c -> c.code > 31 }
                    found[host] = Found(name.ifEmpty { "EV3" }, if (host == CABLE) Address.Network(host, TRUSTED) else Address.Network(host))
                }
            }
        } finally {
            sockets.forEach { it.close() }
        }
        found.values.toList()
    }

    /** Opens a connection, may ask the user to pair. */
    @SuppressLint("MissingPermission")
    suspend fun connect(address: Address): Link = withContext(Dispatchers.IO) {
        when (address) {
            is Address.Bluetooth -> {
                if (!mayConnect()) throw LinkException("Bluetooth is not allowed")
                val a = adapter ?: throw LinkException("this phone has no Bluetooth")
                if (!a.isEnabled) throw LinkException("Bluetooth is off")
                runCatching { a.cancelDiscovery() } // it slows down everything else
                val s = a.getRemoteDevice(address.mac).createRfcommSocketToServiceRecord(SERVICE)
                try {
                    s.connect()
                } catch (e: Exception) {
                    runCatching { s.close() }
                    throw LinkException(e.message ?: "the brick does not answer", e)
                }
                Link(s.inputStream, s.outputStream, s, keys, true).start()
            }
            is Address.Network -> {
                val s = Socket()
                try {
                    s.tcpNoDelay = true
                    s.trafficClass = 0xB8 // the Wi-Fi sends it before other data
                    s.connect(InetSocketAddress(InetAddress.getByName(address.host), if (address.port == 0) PORT else address.port), 3000)
                    s.soTimeout = 8000
                } catch (e: Exception) {
                    runCatching { s.close() }
                    throw LinkException(e.message ?: "the brick does not answer", e)
                }
                val link = Link(s.getInputStream(), s.getOutputStream(), s, keys, address.port != 0)
                s.soTimeout = 0
                link.start()
            }
        }
    }

    private companion object {
        val SERVICE: UUID = UUID.fromString("e5c33017-6b1f-4c0e-9d5a-001653ee3017")
        const val PORT = 3017
        const val TRUSTED = 3018
        const val CABLE = "10.0.1.1"
    }
}
