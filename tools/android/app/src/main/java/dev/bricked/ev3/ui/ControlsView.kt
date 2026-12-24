package dev.bricked.ev3.ui

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import dev.bricked.ev3.drive.Control
import dev.bricked.ev3.drive.Kind
import dev.bricked.ev3.drive.Vehicle
import dev.bricked.ev3.drive.shape
import kotlin.math.PI
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin

/** Colors of controls */
val palette = intArrayOf(0xFFB9BEC2.toInt(), 0xFFE5534B.toInt(), 0xFF57AB5A.toInt(), 0xFF539BF5.toInt(), 0xFFF0A020.toInt(), 0xFFB083F0.toInt(), 0xFF39C5CF.toInt(), 0xFFE3D24B.toInt())

/**
 * Draws all controls and reads all fingers. One View, because it gets every movement of a finger at once
 * and not with the next picture.
 */
@SuppressLint("ViewConstructor")
class ControlsView(context: Context, private val to: Listener) : View(context) {
    interface Listener {
        fun input(source: String, value: Float)
        fun press(c: Control, down: Boolean)
        fun select(id: String?)
        fun changed(c: Control)
    }

    var vehicle: Vehicle = Vehicle(name = "")
        set(value) {
            field = value
            invalidate()
        }
    var editing = false
        set(value) {
            if (field == value) return
            field = value
            release()
        }
    var selected: String? = null
        set(value) {
            field = value
            invalidate()
        }
    var picture: Bitmap? = null
        set(value) {
            field = value
            invalidate()
        }
    var texts: (Control) -> Pair<String, String> = { "" to "" }

    private class Finger(val id: String, var x: Float, var y: Float, val resize: Boolean = false, var turned: Float = 0f)

    private val fingers = HashMap<Int, Finger>()
    private val raw = HashMap<String, FloatArray>() // what is shown: x and y or v
    private val on = HashSet<String>()              // buttons and tilting
    private var unit = resources.displayMetrics.density
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG)
    private val line = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE; strokeCap = Paint.Cap.ROUND }
    private val letters = Paint(Paint.ANTI_ALIAS_FLAG).apply { textAlign = Paint.Align.CENTER }
    private val pixels = Paint().apply { isFilterBitmap = false }
    private val box = RectF()
    private val path = Path()

    /** For small previews: thinner lines and letters */
    fun scale(k: Float) {
        unit = resources.displayMetrics.density * k
        invalidate()
    }

    init {
        contentDescription = context.getString(dev.bricked.ev3.R.string.controls)
        keepScreenOn = true
    }

    private fun rect(c: Control) = RectF(c.x * width, c.y * height, (c.x + c.w) * width, (c.y + c.h) * height)
    private fun values(c: Control) = raw.getOrPut(c.id) { floatArrayOf(if (c.limiter) 1f else 0f, 0f) }

    // ---------------------------------------------------------------- values

    private fun give(c: Control, x: Float, y: Float = 0f) {
        val v = values(c)
        if (v[0] == x && v[1] == y) return
        v[0] = x
        v[1] = y
        when (c.kind) {
            Kind.JOYSTICK, Kind.TILT -> shape(x, y, c.dead, c.curve).let { (sx, sy) ->
                to.input("${c.id}.x", sx)
                to.input("${c.id}.y", sy)
            }
            Kind.DPAD -> {
                to.input("${c.id}.x", x)
                to.input("${c.id}.y", y)
            }
            Kind.SLIDER -> to.input("${c.id}.v", if (c.limiter) x else shape(x, c.dead, c.curve))
            Kind.WHEEL -> to.input("${c.id}.v", shape(x, c.dead, c.curve))
            else -> to.input("${c.id}.v", x)
        }
        invalidate()
    }

    private fun press(c: Control, down: Boolean) {
        if (c.kind == Kind.TILT) {
            if (!down) return
            if (!on.remove(c.id)) on += c.id else give(c, 0f, 0f)
            level = null
            invalidate()
        } else if (c.toggle) {
            if (!down) return
            val now = if (on.remove(c.id)) false else on.add(c.id)
            give(c, if (now) 1f else 0f)
            to.press(c, now)
        } else {
            if (down) on += c.id else if (!on.remove(c.id)) return
            give(c, if (down) 1f else 0f)
            to.press(c, down)
        }
        if (down) performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY)
    }

    /** Everything stops, e.g. when a dialog comes. */
    fun release() {
        fingers.clear()
        for (c in vehicle.controls) {
            if (on.remove(c.id) && c.kind == Kind.BUTTON) to.press(c, false)
            if (!c.limiter) give(c, 0f, 0f)
        }
        invalidate()
    }

    // ---------------------------------------------------------------- tilting and gamepad

    private var level: FloatArray? = null // how the phone was held when it was switched on

    /** Angles in degrees: to the side and forwards */
    fun tilt(side: Float, forward: Float) {
        for (c in vehicle.controls) {
            if (c.kind != Kind.TILT || c.id !in on) continue
            val zero = level ?: floatArrayOf(side, forward).also { level = it }
            give(c, ((side - zero[0]) / c.angle).coerceIn(-1f, 1f), ((forward - zero[1]) / c.angle).coerceIn(-1f, 1f))
        }
    }

    val tilts get() = vehicle.controls.any { it.kind == Kind.TILT }

    fun pad(axes: Map<String, Float>) {
        if (editing) return
        for (c in vehicle.controls) {
            if (c.pad.isEmpty() || fingers.values.any { it.id == c.id }) continue
            when (c.kind) {
                Kind.JOYSTICK, Kind.DPAD -> {
                    val (x, y) = when (c.pad) { "left" -> "lx" to "ly"; "right" -> "rx" to "ry"; "hat" -> "hx" to "hy"; else -> continue }
                    var vx = axes[x] ?: 0f
                    var vy = axes[y] ?: 0f
                    if (c.kind == Kind.DPAD) {
                        vx = if (abs(vx) > 0.5f) kotlin.math.sign(vx) else 0f
                        vy = if (abs(vy) > 0.5f) kotlin.math.sign(vy) else 0f
                    }
                    give(c, vx, vy)
                }
                Kind.SLIDER, Kind.WHEEL -> axes[c.pad]?.let { v -> if (c.limiter) { if (v > 0.05f) give(c, v) } else give(c, if (c.oneWay) v.coerceAtLeast(0f) else v) }
                else -> {}
            }
        }
    }

    fun pad(button: String, down: Boolean) {
        if (!editing) for (c in vehicle.controls) if ((c.kind == Kind.BUTTON || c.kind == Kind.TILT) && c.pad == button) press(c, down)
    }

    // ---------------------------------------------------------------- fingers

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(e: MotionEvent): Boolean {
        if (editing) return edit(e)
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                if (e.actionMasked == MotionEvent.ACTION_DOWN) requestUnbufferedDispatch(e)
                val i = e.actionIndex
                val c = at(e.getX(i), e.getY(i)) ?: return true
                if (fingers.values.any { it.id == c.id }) return true
                val f = Finger(c.id, e.getX(i), e.getY(i))
                fingers[e.getPointerId(i)] = f
                if (c.kind == Kind.BUTTON || c.kind == Kind.TILT) press(c, true) else move(c, f, f.x, f.y)
            }
            MotionEvent.ACTION_MOVE -> for (i in 0 until e.pointerCount) {
                val f = fingers[e.getPointerId(i)] ?: continue
                vehicle.controls.find { it.id == f.id }?.let { move(it, f, e.getX(i), e.getY(i)) }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> fingers.remove(e.getPointerId(e.actionIndex))?.let { f ->
                val c = vehicle.controls.find { it.id == f.id } ?: return true
                when (c.kind) {
                    Kind.BUTTON, Kind.TILT -> press(c, false)
                    Kind.SLIDER, Kind.WHEEL -> if (c.spring && !c.limiter) give(c, 0f)
                    else -> give(c, 0f, 0f)
                }
            }
            MotionEvent.ACTION_CANCEL -> release()
        }
        return true
    }

    private fun at(x: Float, y: Float) = vehicle.controls.lastOrNull { it.kind != Kind.VALUE && it.kind != Kind.SCREEN && rect(it).contains(x, y) }

    private fun move(c: Control, f: Finger, x: Float, y: Float) {
        val r = rect(c)
        val size = min(r.width(), r.height()) / 2
        when (c.kind) {
            Kind.JOYSTICK -> {
                val way = size * (1 - KNOB)
                var dx = (x - r.centerX()) / way
                var dy = (r.centerY() - y) / way
                val length = hypot(dx, dy)
                if (length > 1) { dx /= length; dy /= length }
                give(c, dx, dy)
            }
            Kind.DPAD -> {
                val dx = (x - r.centerX()) / size
                val dy = (r.centerY() - y) / size
                if (hypot(dx, dy) < 0.2f) return give(c, 0f, 0f)
                val part = (atan2(dy, dx) / (PI / 4)).roundToInt() // eight directions
                give(c, cos(part * PI / 4).toFloat().let { if (abs(it) < 0.3f) 0f else kotlin.math.sign(it) }, sin(part * PI / 4).toFloat().let { if (abs(it) < 0.3f) 0f else kotlin.math.sign(it) })
            }
            Kind.SLIDER -> {
                val knob = knob(r, c)
                val k = if (c.vertical) (r.bottom - knob - y) / (r.height() - 2 * knob) else (x - r.left - knob) / (r.width() - 2 * knob)
                give(c, if (c.oneWay || c.limiter) k.coerceIn(0f, 1f) else (2 * k - 1).coerceIn(-1f, 1f))
            }
            Kind.WHEEL -> {
                var turn = atan2(y - r.centerY(), x - r.centerX()) - atan2(f.y - r.centerY(), f.x - r.centerX())
                if (turn > PI) turn -= 2 * PI.toFloat()
                if (turn < -PI) turn += 2 * PI.toFloat()
                if (hypot(x - r.centerX(), y - r.centerY()) < size * 0.15f) return
                f.x = x
                f.y = y
                val full = Math.toRadians(c.angle.toDouble()).toFloat()
                if (turn == 0f && f.turned == 0f && !c.spring) f.turned = values(c)[0] * full
                f.turned = (f.turned + turn).coerceIn(-full, full)
                give(c, f.turned / full)
            }
            else -> {}
        }
    }

    private fun edit(e: MotionEvent): Boolean {
        when (e.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                val chosen = vehicle.controls.find { it.id == selected }
                val corner = chosen?.let { rect(it) }?.takeIf { abs(e.x - it.right) < 28 * unit && abs(e.y - it.bottom) < 28 * unit }
                val c = if (corner != null) chosen else vehicle.controls.lastOrNull { rect(it).contains(e.x, e.y) }
                to.select(c?.id)
                if (c != null) {
                    val r = rect(c)
                    fingers[0] = if (corner != null) Finger(c.id, e.x - r.right, e.y - r.bottom, true) else Finger(c.id, e.x - r.left, e.y - r.top)
                }
            }
            MotionEvent.ACTION_MOVE -> {
                val f = fingers[0] ?: return true
                val c = vehicle.controls.find { it.id == f.id } ?: return true
                fun snap(v: Float) = (v / GRID).roundToInt() * GRID
                val px = snap((e.x - f.x) / width)
                val py = snap((e.y - f.y) / height)
                val new = if (f.resize) c.copy(w = (px - c.x).coerceIn(0.06f, 1 - c.x), h = (py - c.y).coerceIn(0.1f, 1 - c.y))
                else c.copy(x = px.coerceIn(0f, 1 - c.w), y = py.coerceIn(0f, 1 - c.h))
                if (new != c) {
                    vehicle = vehicle.replace(new)
                    to.changed(new)
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> fingers.clear()
        }
        return true
    }

    // ---------------------------------------------------------------- picture

    private fun knob(r: RectF, c: Control) = min(if (c.vertical) r.width() else r.height(), (if (c.vertical) r.height() else r.width()) * 0.3f) / 2
    private fun Int.with(alpha: Int) = this and 0xFFFFFF or (alpha shl 24)

    private fun text(canvas: Canvas, text: String, x: Float, y: Float, size: Float, wide: Float, color: Int, bold: Boolean = false) {
        letters.textSize = size
        letters.color = color
        letters.isFakeBoldText = bold
        val w = letters.measureText(text)
        if (w > wide && w > 0) letters.textSize = size * wide / w
        canvas.drawText(text, x, y - (letters.ascent() + letters.descent()) / 2, letters)
    }

    override fun onDraw(canvas: Canvas) {
        if (editing) {
            fill.color = 0x22FFFFFF
            var x = 0f
            while (x <= 1f) {
                var y = 0f
                while (y <= 1f) {
                    canvas.drawCircle(x * width, y * height, unit, fill)
                    y += GRID * 4
                }
                x += GRID * 2
            }
        }
        for (c in vehicle.controls) {
            draw(canvas, c)
            if (editing && c.id == selected) {
                val r = rect(c)
                line.strokeWidth = 2 * unit
                line.color = 0xFFF0A020.toInt()
                canvas.drawRoundRect(r, 10 * unit, 10 * unit, line)
                fill.color = line.color
                canvas.drawCircle(r.right, r.bottom, 9 * unit, fill)
            }
        }
    }

    private fun draw(canvas: Canvas, c: Control) {
        val r = rect(c)
        val color = palette[c.color]
        val v = values(c)
        val x = r.centerX()
        val y = r.centerY()
        val size = min(r.width(), r.height()) / 2 - 2 * unit
        val held = fingers.values.any { it.id == c.id }
        line.strokeWidth = 2 * unit
        line.color = color.with(if (held) 200 else 90)
        fill.color = color.with(28)
        when (c.kind) {
            Kind.JOYSTICK -> {
                canvas.drawCircle(x, y, size, fill)
                canvas.drawCircle(x, y, size, line)
                line.color = color.with(40)
                canvas.drawLine(x - size * 0.8f, y, x + size * 0.8f, y, line)
                canvas.drawLine(x, y - size * 0.8f, x, y + size * 0.8f, line)
                fill.color = color.with(if (held) 255 else 190)
                canvas.drawCircle(x + v[0] * size * (1 - KNOB), y - v[1] * size * (1 - KNOB), size * KNOB, fill)
                if (c.label.isNotEmpty()) text(canvas, c.label, x, y + size * 0.86f, 12 * unit, size, color.with(200))
            }
            Kind.DPAD -> {
                val arm = size * 0.36f
                path.reset()
                path.addRoundRect(x - arm, y - size, x + arm, y + size, 10 * unit, 10 * unit, Path.Direction.CW)
                box.set(x - size, y - arm, x + size, y + arm)
                val other = Path().apply { addRoundRect(box, 10 * unit, 10 * unit, Path.Direction.CW) }
                path.op(other, Path.Op.UNION)
                canvas.drawPath(path, fill)
                canvas.drawPath(path, line)
                for ((dx, dy) in listOf(0f to 1f, 1f to 0f, 0f to -1f, -1f to 0f)) {
                    val down = (dx != 0f && v[0] == dx) || (dy != 0f && v[1] == dy)
                    fill.color = color.with(if (down) 255 else 130)
                    val a = size * 0.7f
                    val b = arm * 0.55f
                    path.reset()
                    path.moveTo(x + dx * (a + b * 0.7f), y - dy * (a + b * 0.7f))
                    path.lineTo(x + dx * (a - b * 0.5f) - dy * b, y - dy * (a - b * 0.5f) - dx * b)
                    path.lineTo(x + dx * (a - b * 0.5f) + dy * b, y - dy * (a - b * 0.5f) + dx * b)
                    path.close()
                    canvas.drawPath(path, fill)
                }
            }
            Kind.SLIDER -> {
                val k = knob(r, c)
                val part = if (c.oneWay || c.limiter) v[0] else (v[0] + 1) / 2
                val round = min(r.width(), r.height()) / 2
                box.set(r.left + unit, r.top + unit, r.right - unit, r.bottom - unit)
                canvas.drawRoundRect(box, round, round, fill)
                canvas.drawRoundRect(box, round, round, line)
                val kx = if (c.vertical) x else r.left + k + part * (r.width() - 2 * k)
                val ky = if (c.vertical) r.bottom - k - part * (r.height() - 2 * k) else y
                line.color = color.with(if (held) 160 else 70)
                line.strokeWidth = 5 * unit
                val from = if (c.oneWay || c.limiter) 0f else 0.5f
                if (c.vertical) canvas.drawLine(x, r.bottom - k - from * (r.height() - 2 * k), x, ky, line) else canvas.drawLine(r.left + k + from * (r.width() - 2 * k), y, kx, y, line)
                fill.color = color.with(if (held) 255 else 190)
                canvas.drawCircle(kx, ky, k * 0.82f, fill)
                val name = c.label.ifEmpty { if (c.limiter) "${(v[0] * 100).roundToInt()}%" else "" }
                if (name.isNotEmpty()) text(canvas, name, kx, ky, k * 0.7f, k * 1.3f, 0xFF15181A.toInt(), true)
            }
            Kind.WHEEL -> {
                canvas.save()
                canvas.rotate(v[0] * c.angle, x, y)
                line.strokeWidth = size * 0.17f
                line.color = color.with(if (held) 255 else 190)
                canvas.drawCircle(x, y, size * 0.9f, line)
                line.strokeWidth = size * 0.13f
                canvas.drawLine(x - size * 0.8f, y, x + size * 0.8f, y, line)
                canvas.drawLine(x, y, x, y + size * 0.8f, line)
                fill.color = color
                canvas.drawCircle(x, y, size * 0.2f, fill)
                fill.color = 0xFFF0A020.toInt()
                canvas.drawCircle(x, y - size * 0.9f, size * 0.07f, fill)
                canvas.restore()
            }
            Kind.BUTTON, Kind.TILT -> {
                val down = c.id in on
                fill.color = color.with(if (down) 255 else 60)
                box.set(r.left + unit, r.top + unit, r.right - unit, r.bottom - unit)
                val round = min(16 * unit, min(r.width(), r.height()) / 2)
                canvas.drawRoundRect(box, round, round, fill)
                canvas.drawRoundRect(box, round, round, line)
                val ink = if (down) 0xFF15181A.toInt() else color
                if (c.kind == Kind.TILT) {
                    line.strokeWidth = 4 * unit
                    line.color = ink
                    canvas.save()
                    canvas.rotate(v[0] * 60, x, y)
                    box.set(x - size * 0.5f, y - size * 0.28f - v[1] * size * 0.2f, x + size * 0.5f, y + size * 0.28f - v[1] * size * 0.2f)
                    canvas.drawRoundRect(box, 6 * unit, 6 * unit, line)
                    canvas.restore()
                    text(canvas, c.label.ifEmpty { context.getString(if (down) dev.bricked.ev3.R.string.tilt_on else dev.bricked.ev3.R.string.tilt_off) }, x, r.bottom - 14 * unit, 12 * unit, r.width() - 12 * unit, ink)
                } else {
                    val name = c.label.ifEmpty { c.actions.firstOrNull { it.text.isNotEmpty() }?.text?.substringAfterLast('/')?.substringBeforeLast('.') ?: "" }
                    text(canvas, name, x, y, min(r.height() * 0.42f, 26 * unit), r.width() - 14 * unit, ink, true)
                }
            }
            Kind.VALUE -> {
                val (name, value) = texts(c)
                box.set(r)
                canvas.drawRoundRect(box, 12 * unit, 12 * unit, fill)
                text(canvas, c.label.ifEmpty { name }, x, r.top + r.height() * 0.25f, min(r.height() * 0.22f, 13 * unit), r.width() - 10 * unit, color.with(190))
                text(canvas, value, x, r.top + r.height() * 0.63f, min(r.height() * 0.45f, 30 * unit), r.width() - 10 * unit, color, true)
            }
            Kind.SCREEN -> {
                val k = min(r.width() / 178, r.height() / 128)
                box.set(x - 89 * k, y - 64 * k, x + 89 * k, y + 64 * k)
                fill.color = 0xFFB4C4A8.toInt()
                canvas.drawRoundRect(box.left - 3 * unit, box.top - 3 * unit, box.right + 3 * unit, box.bottom + 3 * unit, 5 * unit, 5 * unit, fill)
                picture?.let { canvas.drawBitmap(it, null, box, pixels) }
            }
        }
    }

    private companion object {
        const val KNOB = 0.36f
        const val GRID = 0.01f
    }
}
