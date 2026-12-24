package dev.bricked.ev3.drive

/** How somebody steers */
enum class Style { STICK, SPLIT, SLIDERS, WHEEL, TILT }

/** What a motor is for */
enum class Role { NONE, LEFT, RIGHT, DRIVE, STEER, BUTTONS, SLIDER, ANGLE }

/** TANK turns with the speed of its sides, CAR with a motor that steers, OTHER does not drive, e.g. a crane. */
enum class Body(val roles: List<Role>) {
    TANK(listOf(Role.NONE, Role.LEFT, Role.RIGHT, Role.BUTTONS, Role.SLIDER, Role.ANGLE)),
    CAR(listOf(Role.NONE, Role.DRIVE, Role.STEER, Role.BUTTONS, Role.SLIDER, Role.ANGLE)),
    OTHER(listOf(Role.NONE, Role.BUTTONS, Role.SLIDER, Role.ANGLE)),
}

/** Ready vehicles, which can be changed afterwards */
object Templates {
    data class Limits(val speed: Float, val ramp: Int, val down: Int)

    data class Plan(
        val name: String,
        val body: Body,
        val style: Style = Style.STICK,
        val roles: List<Role>,     // A to D
        val inverted: List<Boolean> = List(4) { false },
        val drive: Limits = Limits(1f, 100, 100),
        val tools: Limits = Limits(0.5f, 0, 0),
        val horn: Boolean = true,
        val screen: Boolean = false,
        val sensors: List<Int> = emptyList(), // ports from 1
    ) {
        /** Every way of driving needs its motors. */
        val complete get() = when (body) {
            Body.TANK -> Role.LEFT in roles && Role.RIGHT in roles
            Body.CAR -> Role.DRIVE in roles && Role.STEER in roles
            Body.OTHER -> true
        }
    }

    fun styles(body: Body) = Style.entries.filter { body != Body.CAR || it != Style.SLIDERS }

    fun create(p: Plan): Vehicle {
        val c = mutableListOf<Control>()
        val car = p.body == Body.CAR
        var forward = emptyList<Input>()
        var turn = emptyList<Input>()
        var left = emptyList<Input>()
        var right = emptyList<Input>()
        val pedals = {
            c += Control("gas", Kind.SLIDER, 0.86f, 0.3f, 0.11f, 0.62f, "+", 2, oneWay = true, pad = "rt")
            c += Control("back", Kind.SLIDER, 0.73f, 0.45f, 0.11f, 0.47f, "\u2212", 1, oneWay = true, pad = "lt")
            forward = listOf(Input("gas.v", 1f), Input("back.v", -1f))
        }
        if (p.body != Body.OTHER) when (p.style) {
            Style.STICK -> {
                c += Control("stick", Kind.JOYSTICK, 0.62f, 0.27f, 0.34f, 0.65f, pad = "left")
                forward = listOf(Input("stick.y", 1f))
                turn = listOf(Input("stick.x", if (car) 1f else 0.7f))
            }
            Style.SPLIT -> {
                c += Control("speed", Kind.SLIDER, 0.05f, 0.24f, 0.14f, 0.68f, pad = "ly")
                c += Control("turn", Kind.SLIDER, 0.6f, 0.6f, 0.36f, 0.3f, vertical = false, pad = "rx")
                forward = listOf(Input("speed.v", 1f))
                turn = listOf(Input("turn.v", if (car) 1f else 0.7f))
            }
            Style.SLIDERS -> {
                c += Control("left", Kind.SLIDER, 0.05f, 0.24f, 0.14f, 0.68f, pad = "ly")
                c += Control("right", Kind.SLIDER, 0.81f, 0.24f, 0.14f, 0.68f, pad = "ry")
                left = listOf(Input("left.v", 1f))
                right = listOf(Input("right.v", 1f))
            }
            Style.WHEEL -> {
                c += Control("wheel", Kind.WHEEL, 0.03f, 0.27f, 0.34f, 0.65f, pad = "lx")
                pedals()
                turn = listOf(Input("wheel.v", if (car) 1f else 0.7f))
            }
            Style.TILT -> {
                c += Control("tilt", Kind.TILT, 0.04f, 0.55f, 0.2f, 0.36f, angle = 35)
                pedals()
                turn = listOf(Input("tilt.x", if (car) 1f else 0.7f))
            }
        }
        if (p.style != Style.SLIDERS) {
            left = forward + turn
            right = forward + turn.map { it.copy(gain = -it.gain) }
        }
        // free places for the horn and the other motors, from the left
        val places = when {
            p.body == Body.OTHER -> listOf(0.1f, 0.3f, 0.61f, 0.81f, 0.455f)
            p.style == Style.STICK -> listOf(0.04f, 0.16f, 0.28f, 0.4f, 0.51f)
            p.style == Style.WHEEL -> listOf(0.39f, 0.5f, 0.61f)
            p.style == Style.TILT -> listOf(0.27f, 0.38f, 0.49f, 0.6f)
            else -> listOf(0.24f, 0.35f, 0.47f)
        }
        var used = 0
        val motors = p.roles.mapIndexed { i, role ->
            val invert = p.inverted[i]
            val port = ('A' + i).toString()
            val tool = MotorSetup(mode = Mode.SPEED, invert = invert, limit = p.tools.speed, ramp = p.tools.ramp, down = p.tools.down, halt = Halt.HOLD)
            val driving = MotorSetup(invert = invert, limit = p.drive.speed, ramp = p.drive.ramp, down = p.drive.down)
            when (role) {
                Role.NONE -> MotorSetup()
                Role.LEFT -> driving.copy(inputs = left)
                Role.RIGHT -> driving.copy(inputs = right)
                Role.DRIVE -> driving.copy(inputs = forward)
                Role.STEER -> MotorSetup(turn, Mode.POSITION, invert, limit = 0.8f, range = 45)
                Role.BUTTONS -> {
                    val pads = listOf("y" to "a", "r1" to "l1").getOrElse(used) { "" to "" }
                    val x = places.getOrNull(used++) ?: return@mapIndexed tool
                    c += Control("up$port", Kind.BUTTON, x, 0.55f, 0.09f, 0.17f, "$port \u25B2", 3, pad = pads.first)
                    c += Control("down$port", Kind.BUTTON, x, 0.75f, 0.09f, 0.17f, "$port \u25BC", 3, pad = pads.second)
                    tool.copy(inputs = listOf(Input("up$port.v", 1f), Input("down$port.v", -1f)))
                }
                Role.SLIDER, Role.ANGLE -> {
                    val x = places.getOrNull(used++) ?: return@mapIndexed tool
                    c += Control("tool$port", Kind.SLIDER, x, 0.55f, 0.09f, 0.37f, port, 3, spring = role == Role.SLIDER)
                    tool.copy(inputs = listOf(Input("tool$port.v", 1f)), mode = if (role == Role.ANGLE) Mode.POSITION else Mode.SPEED, range = 90)
                }
            }
        }
        if (p.horn) places.getOrNull(maxOf(used, 2).coerceAtLeast(if (p.style == Style.STICK || p.body == Body.OTHER) 4 else 0))?.let {
            c += Control("horn", Kind.BUTTON, it, 0.75f, 0.09f, 0.17f, "\u266A", 4, pad = "x", actions = listOf(Action(Act.TONE, a = 440, b = 300)))
        }
        p.sensors.forEachIndexed { i, port -> c += Control("sensor$port", Kind.VALUE, 0.02f + 0.09f * i, 0.13f, 0.085f, 0.11f, source = "$port.0") }
        if (p.screen) c += Control("screen", Kind.SCREEN, 0.39f, 0.16f, 0.22f, 0.36f)
        return Vehicle(name = p.name, controls = c, motors = motors)
    }

    /** Where a new control fits */
    fun place(v: Vehicle, w: Float, h: Float): Pair<Float, Float> {
        var y = 0.16f
        while (y + h <= 1f) {
            var x = 0.02f
            while (x + w <= 1f) {
                if (v.controls.none { x < it.x + it.w && it.x < x + w && y < it.y + it.h && it.y < y + h }) return x to y
                x += 0.04f
            }
            y += 0.04f
        }
        return (1 - w) / 2 to (1 - h) / 2
    }
}
