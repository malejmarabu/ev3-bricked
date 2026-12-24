package dev.bricked.ev3

import dev.bricked.ev3.drive.*
import dev.bricked.ev3.link.*
import java.net.Socket
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Assume.assumeTrue
import org.junit.Test

/** Needs ev3link with simulated motors, its trusted port is in EV3_TEST_PORT. */
class LinkTest {
    private val port = System.getenv("EV3_TEST_PORT")?.toInt() ?: 0

    private class Memory : Keys {
        val all = HashMap<String, ByteArray>()
        override val id = "0123456789abcdef0123456789abcdef"
        override val name = "Test phone"
        override fun key(serial: String) = all[serial]
        override fun remember(serial: String, name: String, key: ByteArray) { all[serial] = key }
    }

    private fun connect(keys: Keys, to: Int = port, pair: Boolean = true): Link {
        val s = Socket("127.0.0.1", to).apply { tcpNoDelay = true }
        return Link(s.getInputStream(), s.getOutputStream(), s, keys, pair).start()
    }

    @Test fun everything() = runBlocking {
        assumeTrue(port != 0)
        val keys = Memory()
        val link = connect(keys)
        assertEquals(link.serial, JSONObject(link.request("info").decodeToString()).getString("serial"))
        val blob = ByteArray(300_000) { (it * 7).toByte() }
        link.upload("android/\u017E blob", false, blob.inputStream()) {}
        assertArrayEquals(blob, link.request("get", "android/\u017E blob"))
        assertEquals(3 to "x\n", link.shell("echo x; exit 3"))
        assertEquals(2944, link.follow("mirror", "50").first().size)
        assertTrue(runCatching { link.request("get", "none") }.exceptionOrNull() is LinkException)

        // the second time with the key, also over Wi-Fi
        connect(keys, port - 1, false).close()
        assertTrue(runCatching { connect(Memory(), port - 1, false) }.exceptionOrNull() is DeniedException)

        val v = Templates.create(Templates.Plan("tank", Body.TANK, roles = listOf(Role.LEFT, Role.RIGHT, Role.NONE, Role.NONE)))
        var ended = "no"
        val d = Driver(link, Mixer(v)) { ended = it ?: "good" }.start()
        repeat(100) {
            d.set("stick.y", 0.5f + it / 200f)
            Thread.sleep(5)
        }
        var moving = false
        repeat(100) {
            if (d.motors.count { it.connected && it.speed > 500 } == 2) {
                moving = true
                return@repeat
            }
            Thread.sleep(10)
        }
        assertTrue("ready", d.ready)
        assertTrue("speed ${d.motors}", moving)
        assertTrue("latency ${d.latency}", d.latency in 0.01f..30f)
        println("latency ${d.latency} ms")
        d.stop()
        Thread.sleep(500)
        assertEquals("good", ended)
        val state = JSONObject(link.follow("watch", "50").first().decodeToString())
        assertTrue(kotlin.math.abs(state.getJSONArray("motors").getJSONObject(0).getInt("speed")) < 20)

        // refused while a program runs
        link.upload("wait.sh", true, "sleep 2".byteInputStream()) {}
        link.open("run", "wait.sh")
        Thread.sleep(400)
        Driver(link, Mixer(v)) { ended = it ?: "good" }.start()
        Thread.sleep(400)
        assertTrue(ended, "is running" in ended)
        link.request("stop")
        link.close()
    }
}
