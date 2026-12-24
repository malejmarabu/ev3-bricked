package dev.bricked.ev3

import dev.bricked.ev3.drive.*
import dev.bricked.ev3.drive.Target
import dev.bricked.ev3.link.*
import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test

class DriveTest {
    private fun Mixer.at(ms: Long) = step(1 + ms * 1_000_000).first
    private val tank = Templates.create(Templates.Plan("tank", Body.TANK, roles = listOf(Role.NONE, Role.LEFT, Role.RIGHT, Role.NONE),
        inverted = listOf(false, false, true, false), drive = Templates.Limits(1f, 0, 0)))

    @Test fun tankTurnsRight() {
        val m = Mixer(tank)
        m.set("stick.x", 1f)
        val t = m.at(0)
        assertEquals(Target(Target.POWER, 700), t[1])
        assertEquals("the right motor is mounted the other way", Target(Target.POWER, 700), t[2])
        assertEquals(Target.FREE, t[0].mode)
    }

    @Test fun stopsAndLimits() {
        val m = Mixer(tank)
        m.set("stick.y", 1f)
        assertEquals(1000, m.at(0)[1].value)
        m.release()
        assertEquals(Target(Target.BRAKE), m.at(1)[1])
        val limited = Mixer(tank.copy(controls = tank.controls + Control("l", Kind.SLIDER, 0f, 0f, 0.1f, 0.5f, limiter = true)))
        limited.set("stick.y", 1f)
        assertEquals("not touched yet", 1000, limited.at(0)[1].value)
        limited.set("l.v", 0.5f)
        assertEquals(500, limited.at(1)[1].value)
        limited.release()
        assertEquals("a limiter stays", 0.5f, limited.get("l.v"))
    }

    @Test fun slowStartAndStop() {
        val m = Mixer(tank.motor(1, tank.motors[1].copy(ramp = 100, down = 200)))
        m.at(0)
        m.set("stick.y", 1f)
        m.at(1000) // a long time without a change is not a part of the start
        val (t, moving) = m.step(1 + 1_045_000_000)
        assertEquals(500, t[1].value)
        assertTrue(moving)
        assertEquals(1000, m.at(1110)[1].value)
        m.set("stick.y", 0f)
        assertEquals(975, m.at(1200)[1].value)
        assertEquals(500, m.at(1295)[1].value)
        m.halt()
        assertEquals("STOP does not wait", Target.BRAKE, m.at(1300)[1].mode)
    }

    @Test fun armsStay() {
        val v = Templates.create(Templates.Plan("arm", Body.CAR, Style.STICK, listOf(Role.DRIVE, Role.STEER, Role.ANGLE, Role.NONE)))
        val m = Mixer(v)
        assertEquals("does not move at the start", listOf(Target.POSITION, Target.BRAKE), m.at(0).subList(1, 3).map { it.mode })
        m.set("toolC.v", 0.5f)
        assertEquals(Target(Target.POSITION, 45, 50), m.at(1)[2])
        m.halt()
        m.set("toolC.v", 0f) // the control goes back on the screen
        assertEquals("STOP does not turn anything back", listOf(Target.BRAKE, Target.BRAKE), m.at(2).subList(1, 3).map { it.mode })
        m.set("stick.x", 1f)
        assertEquals(listOf(Target.POSITION, Target.BRAKE), m.at(3).subList(1, 3).map { it.mode })
    }

    @Test fun otherDirection() {
        assertEquals(0.5f, ramped(1f, -1f, 50f, 1000, 100), 1e-4f)
        assertEquals("first to zero, then faster", -0.1f, ramped(1f, -1f, 200f, 1000, 100), 1e-4f)
        assertEquals(-1f, ramped(1f, -1f, 0f, 0, 0))
        assertEquals(0.75f, ramped(1f, 0.5f, 50f, 0, 200), 1e-4f)
    }

    @Test fun carSteers() {
        for (style in Templates.styles(Body.CAR)) {
            val v = Templates.create(Templates.Plan("car", Body.CAR, style, listOf(Role.DRIVE, Role.DRIVE, Role.STEER, Role.BUTTONS), drive = Templates.Limits(0.6f, 0, 0)))
            val m = Mixer(v)
            assertEquals(Target(Target.POSITION, 0, 80), m.at(0)[2])
            m.set(v.motors[2].inputs[0].source, -1f)
            m.set(v.motors[0].inputs[0].source, 1f)
            m.set("upD.v", 1f)
            val t = m.at(1)
            assertEquals(-45, t[2].value)
            assertEquals("two motors drive together", listOf(600, 600), t.take(2).map { it.value })
            assertEquals(Target(Target.SPEED, 500, 5), t[3])
        }
    }

    @Test fun templatesDoNotOverlap() {
        for (body in Body.entries) for (style in Templates.styles(body)) for (helper in listOf(Role.BUTTONS, Role.SLIDER, Role.ANGLE)) {
            val drive = when (body) { Body.TANK -> listOf(Role.LEFT, Role.RIGHT); Body.CAR -> listOf(Role.DRIVE, Role.STEER); Body.OTHER -> listOf(helper, helper) }
            val v = Templates.create(Templates.Plan("x", body, style, drive + helper + helper, screen = true, sensors = listOf(1, 2, 3, 4)))
            assertTrue("$body $style", v.controls.any { it.id == "horn" } && v.motors.all { it.inputs.isNotEmpty() })
            for (a in v.controls) {
                assertTrue("$style ${a.id}", a.x >= 0 && a.y >= 0 && a.x + a.w <= 1 && a.y + a.h <= 1)
                for (b in v.controls) if (a.id < b.id) assertFalse("$body $style ${a.id} ${b.id}", a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h)
            }
            for (m in v.motors) for (i in m.inputs) assertTrue(v.controls.any { c -> c.kind.axes.any { "${c.id}.$it" == i.source } })
        }
    }

    @Test fun shapes() {
        assertEquals(0f, shape(0.05f, 0.06f, 0.3f))
        assertEquals(-1f, shape(-1f, 0.06f, 0.3f), 1e-4f)
        assertTrue(shape(0.5f, 0f, 0.5f) < 0.5f)
        val (x, y) = shape(0.3f, 0.6f, 0.1f, 0.5f)
        assertEquals("the direction stays", 2f, y / x, 1e-4f)
        assertEquals(0f to 0f, shape(0f, 0f, 0f, 0f))
    }

    @Test fun fileAndBack() {
        assertEquals("a file without it", 300, MotorSetup.of(JSONObject("""{"ramp":300}""")).down)
        val v = tank.copy(together = true).replace(tank.controls[0].copy(label = "Páka", actions = listOf(Action(Act.SHELL, "reboot"), Action(Act.TONE, a = 440))))
        assertEquals(v, Vehicle.of(JSONObject(v.json().toString()), true))
        val foreign = Vehicle.of(JSONObject(v.json().toString()), false)
        assertNotEquals(v.id, foreign.id)
        assertEquals("no commands from others", listOf(Act.TONE), foreign.controls[0].actions.map { it.act })
        assertTrue(runCatching { Vehicle.of(JSONObject("{}"), false) }.isFailure)
        val broken = Vehicle.of(JSONObject("""{"ev3vehicle":1,"controls":[{"id":"a","kind":"SLIDER","x":9,"w":-3},{"id":"b","kind":"?"}],"motors":[{"limit":99}]}"""), false)
        assertTrue(broken.controls.single().let { it.x + it.w <= 1.001f && it.w > 0 } && broken.motors.size == 4 && broken.motors[0].limit == 1f)
    }

    @Test fun frame() {
        val f = Mixer.frame(0x1234, listOf(Target(Target.POWER, -1000), Target(Target.POSITION, 45, 80), Target(Target.FREE), Target(Target.BRAKE)))
        assertEquals("123403fc180005002d50ff00000001000000", f.hex())
    }

    @Test fun words() {
        assertEquals("a%20b%2B%09%C5%BE", quote("a b+\t\u017E"))
        assertEquals("a b+\u017E", unquote("a%20b+%C5%BE"))
        assertEquals(Address.Network("10.0.0.2", 0), Address.parse(" 10.0.0.2 "))
        assertEquals(Address.Bluetooth("00:16:53:AA:BB:CC"), Address.parse("00:16:53:aa:bb:cc"))
        assertNull(Address.parse("a:b"))
    }
}
