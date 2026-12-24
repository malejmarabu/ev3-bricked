package dev.bricked.ev3

import android.app.Application
import android.content.Context
import android.os.Build
import android.util.AtomicFile
import dev.bricked.ev3.drive.Vehicle
import dev.bricked.ev3.link.Address
import dev.bricked.ev3.link.Finder
import dev.bricked.ev3.link.Found
import dev.bricked.ev3.link.Keys
import dev.bricked.ev3.link.hex
import dev.bricked.ev3.link.unhex
import java.io.File
import java.security.SecureRandom
import kotlinx.coroutines.flow.MutableStateFlow
import org.json.JSONArray
import org.json.JSONObject

class App : Application() {
    lateinit var bricks: Bricks
        private set
    lateinit var finder: Finder
        private set
    lateinit var session: Session
        private set
    lateinit var garage: Garage
        private set

    override fun onCreate() {
        super.onCreate()
        bricks = Bricks(this)
        finder = Finder(this, bricks)
        session = Session(this)
        garage = Garage(this)
    }
}

/** Bricks that this phone knows. The keys never leave it. */
class Bricks(context: Context) : Keys {
    private val store = context.getSharedPreferences("keys", Context.MODE_PRIVATE)

    override val id: String = store.getString("id", null) ?: ByteArray(16).also(SecureRandom()::nextBytes).hex().also { store.edit().putString("id", it).apply() }
    override val name: String = Build.MODEL

    private fun brick(serial: String) = JSONObject(store.getString("brick $serial", null) ?: "{}")
    override fun key(serial: String) = brick(serial).optString("key").takeIf { it.length == 64 }?.unhex()
    override fun remember(serial: String, name: String, key: ByteArray) =
        store.edit().putString("brick $serial", brick(serial).put("name", name).put("key", key.hex()).toString()).apply()

    var last: Found?
        get() = store.getString("last", null)?.let { text ->
            val o = JSONObject(text)
            Address.parse(o.getString("address"))?.let { Found(o.getString("name"), it) }
        }
        set(value) = store.edit().putString("last", value?.let { JSONObject().put("name", it.name).put("address", it.address.text).toString() }).apply()
}

/** The vehicles of the user in one file */
class Garage(context: Context) {
    private val file = AtomicFile(File(context.filesDir, "vehicles.json"))
    val vehicles = MutableStateFlow(load())

    private fun load(): List<Vehicle> = runCatching {
        val all = JSONArray(file.readFully().decodeToString())
        (0 until all.length()).mapNotNull { runCatching { Vehicle.of(all.getJSONObject(it), true) }.getOrNull() }
    }.getOrDefault(emptyList())

    private fun save(all: List<Vehicle>) {
        vehicles.value = all
        val out = file.startWrite()
        try {
            out.write(JSONArray(all.map { it.json() }).toString().toByteArray())
            file.finishWrite(out)
        } catch (_: java.io.IOException) {
            file.failWrite(out)
        }
    }

    fun put(v: Vehicle) = save(if (vehicles.value.any { it.id == v.id }) vehicles.value.map { if (it.id == v.id) v else it } else vehicles.value + v)
    fun remove(id: String) = save(vehicles.value.filter { it.id != id })
}
