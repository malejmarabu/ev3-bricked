package dev.bricked.ev3.link

import java.io.BufferedInputStream
import java.io.Closeable
import java.io.IOException
import java.io.InputStream
import java.io.OutputStream
import java.net.URLDecoder
import java.net.URLEncoder
import java.nio.ByteBuffer
import java.security.MessageDigest
import java.security.SecureRandom
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.locks.ReentrantLock
import javax.crypto.Mac
import javax.crypto.spec.SecretKeySpec
import kotlin.concurrent.thread
import kotlin.concurrent.withLock
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.flowOn
import kotlinx.coroutines.withContext

open class LinkException(text: String, cause: Throwable? = null) : IOException(text, cause)

/** The brick does not know this phone. */
class DeniedException(val brick: String) : LinkException("$brick does not know this phone")

fun ByteArray.hex() = joinToString("") { "%02x".format(it) }
fun String.unhex() = ByteArray(length / 2) { substring(2 * it, 2 * it + 2).toInt(16).toByte() }

fun mac(key: ByteArray): Mac = Mac.getInstance("HmacSHA256").apply { init(SecretKeySpec(key, "HmacSHA256")) }

fun sign(key: ByteArray, vararg parts: ByteArray): ByteArray = mac(key).run {
    parts.forEach(::update)
    doFinal()
}

fun quote(text: String): String = URLEncoder.encode(text, "UTF-8").replace("+", "%20")
fun unquote(text: String): String = URLDecoder.decode(text.replace("+", "%2B"), "UTF-8")

/** Who this phone is and the keys that it has got from bricks */
interface Keys {
    val id: String
    val name: String
    fun key(serial: String): ByteArray?
    fun remember(serial: String, name: String, key: ByteArray)
}

/** One request. The data comes into the channel, or directly to the function when a delay matters. */
class Stream internal constructor(private val link: Link, val number: Int, private val direct: ((ByteArray) -> Unit)?) {
    val data = Channel<ByteArray>(Channel.UNLIMITED)

    @Volatile var result: String? = null
        private set
    @Volatile var error: String? = null
        private set

    fun send(bytes: ByteArray) = link.send('D', number, bytes)
    fun end() = link.send('E', number)
    fun cancel() = link.send('X', number)

    /** Everything, then the result */
    suspend fun read(): ByteArray {
        val out = java.io.ByteArrayOutputStream()
        for (part in data) out.write(part)
        return out.toByteArray()
    }

    internal fun received(bytes: ByteArray) {
        if (direct != null) direct(bytes) else data.trySend(bytes)
    }

    internal fun ended(text: String) {
        val value = text.substringAfter('\t', "")
        if (text.startsWith("ok")) {
            result = value
            data.close()
        } else {
            error = value
            data.close(LinkException(value))
        }
    }
}

/** A connection to ev3link on the brick. The protocol is described in system/ev3link/README.md. */
class Link(input: InputStream, private val output: OutputStream, private val closer: Closeable, keys: Keys, mayPair: Boolean) {
    val serial: String
    val name: String

    /** Called once from any thread. */
    @Volatile var onClose: (() -> Unit)? = null

    @Volatile var closed = false
        private set

    private val input = BufferedInputStream(input, 32768)
    private val streams = ConcurrentHashMap<Int, Stream>()
    private val signOut: Mac
    private val signIn: Mac
    private val writing = ReentrantLock(true) // fair: driving gets its turn between the parts of a file
    @Suppress("PLATFORM_CLASS_MAPPED_TO_KOTLIN") private val state = Object()
    private var pings = 0
    private var unconfirmed = 0
    private var sent = 0
    private var next = 0
    @Volatile private var heard = System.nanoTime()

    init {
        try {
            val hello = line().split(" ")
            if (hello.size < 6 || hello[0] != "EV3LINK" || hello[1] != "1") throw LinkException("this is not an EV3 with Bricked OS")
            serial = hello[2]
            name = unquote(hello[3])
            val mine = ByteArray(16).also(SecureRandom()::nextBytes)
            val nonces = hello[4].unhex() + mine
            var key = keys.key(serial)
            val proof = key?.let { sign(it, "computer".toByteArray(), nonces, keys.id.toByteArray()).hex() } ?: "-"
            output.write("HELLO ${keys.id} ${quote(keys.name)} ${mine.hex()} $proof\n".toByteArray())
            output.flush()
            val answer = line().split(" ")
            when {
                answer[0] == "OK" && key != null ->
                    if (!MessageDigest.isEqual(answer[1].unhex(), sign(key, "brick".toByteArray(), nonces)))
                        throw LinkException("this is not the brick that it claims to be")
                answer[0] == "KEY" && mayPair -> key = answer[1].unhex().also { if (it.size != 32) throw LinkException("wrong key") }
                else -> throw DeniedException(name)
            }
            keys.remember(serial, name, key)
            signOut = mac(sign(key, "to brick".toByteArray(), nonces))
            signIn = mac(sign(key, "to computer".toByteArray(), nonces))
        } catch (e: Exception) {
            runCatching { closer.close() }
            throw e as? LinkException ?: LinkException(e.message ?: "the connection was lost", e)
        }
    }

    /** Separate from the constructor, so that nobody hears of an object that is not complete */
    fun start(): Link {
        heard = System.nanoTime()
        thread(name = "ev3-read", priority = Thread.MAX_PRIORITY, isDaemon = true) { receive() }
        thread(name = "ev3-ping", isDaemon = true) { ping() }
        return this
    }

    private fun line(): String {
        val out = StringBuilder()
        while (true) {
            val c = input.read()
            if (c < 0 || out.length > 1024) throw LinkException("the connection was closed")
            if (c == '\n'.code) return out.toString()
            out.append(c.toChar())
        }
    }

    private fun tag(mac: Mac, count: Int, head: ByteArray, data: ByteArray): ByteArray {
        mac.update(ByteBuffer.allocate(4).putInt(count).array())
        mac.update(head)
        mac.update(data)
        return mac.doFinal().copyOf(TAG)
    }

    /** A slow connection must not collect more data than it can send soon. */
    private fun window(size: Int) {
        synchronized(state) {
            unconfirmed += size
            if (unconfirmed < CONFIRM) return
            unconfirmed = 0
        }
        send('P', 0)
        synchronized(state) { while (pings > WINDOW && !closed) state.wait(1000) }
    }

    internal fun send(type: Char, number: Int, data: ByteArray = EMPTY) {
        if (type == 'D' && data.size > SMALL) window(data.size)
        if (type == 'P') synchronized(state) { pings++ }
        val head = byteArrayOf(type.code.toByte(), (number shr 8).toByte(), number.toByte(), (data.size shr 8).toByte(), data.size.toByte())
        try {
            writing.withLock {
                output.write(head + data + tag(signOut, sent, head, data)) // one write is one packet
                output.flush()
                sent++
            }
        } catch (e: IOException) {
            close()
            throw LinkException("the connection was lost", e)
        }
    }

    fun open(vararg words: String, direct: ((ByteArray) -> Unit)? = null): Stream {
        val stream = synchronized(streams) {
            do next = next % 65535 + 1 while (streams.containsKey(next))
            Stream(this, next, direct).also { streams[next] = it }
        }
        if (closed) throw LinkException("the connection was lost")
        send('O', stream.number, words.joinToString("\t") { quote(it) }.toByteArray())
        return stream
    }

    /** Waits for the end of a request. */
    suspend fun request(vararg words: String): ByteArray = withContext(Dispatchers.IO) { open(*words).read() }

    /** The data of a request that goes on until nobody listens */
    fun follow(vararg words: String): Flow<ByteArray> = flow {
        val stream = open(*words)
        try {
            for (part in stream.data) emit(part)
        } finally {
            if (!closed && stream.result == null && stream.error == null) runCatching { stream.cancel() }
        }
    }.flowOn(Dispatchers.IO)

    /** A command of the shell: exit code and output */
    suspend fun shell(command: String): Pair<Int, String> = withContext(Dispatchers.IO) {
        val s = open("exec", command)
        val text = s.read().decodeToString()
        (s.result?.toIntOrNull() ?: 0) to text
    }

    suspend fun upload(path: String, executable: Boolean, from: InputStream, progress: (Long) -> Unit) = withContext(Dispatchers.IO) {
        val s = open("put", path, if (executable) "x" else "-")
        try {
            val buffer = ByteArray(PART)
            var done = 0L
            while (true) {
                val n = from.read(buffer)
                if (n < 0) break
                s.send(buffer.copyOf(n))
                done += n
                progress(done)
            }
            s.end()
            s.read()
        } catch (e: CancellationException) {
            runCatching { s.cancel() }
            throw e
        }
    }

    private fun receive() {
        try {
            val head = ByteArray(5)
            var count = 0
            while (true) {
                exactly(head)
                val number = (head[1].toInt() and 255 shl 8) or (head[2].toInt() and 255)
                val data = ByteArray((head[3].toInt() and 255 shl 8) or (head[4].toInt() and 255)).also(::exactly)
                val tag = ByteArray(TAG).also(::exactly)
                if (!MessageDigest.isEqual(tag, tag(signIn, count++, head, data))) throw IOException("wrong signature")
                heard = System.nanoTime()
                when (head[0].toInt().toChar()) {
                    'P' -> synchronized(state) { pings--; state.notifyAll() }
                    'D' -> streams[number]?.received(data)
                    'R' -> streams.remove(number)?.ended(data.decodeToString())
                }
            }
        } catch (_: IOException) {
            close()
        }
    }

    private fun exactly(buffer: ByteArray) {
        var at = 0
        while (at < buffer.size) {
            val n = input.read(buffer, at, buffer.size - at)
            if (n < 0) throw IOException("closed")
            at += n
        }
    }

    private fun ping() {
        while (!closed) {
            Thread.sleep(3000)
            if (System.nanoTime() - heard > SILENCE) return close()
            if (runCatching { send('P', 0) }.isFailure) return
        }
    }

    fun close() {
        synchronized(state) {
            if (closed) return
            closed = true
            state.notifyAll()
        }
        runCatching { closer.close() }
        for (s in streams.values) s.ended("error\tthe connection was lost")
        streams.clear()
        onClose?.invoke()
    }

    private companion object {
        val EMPTY = ByteArray(0)
        const val TAG = 8
        const val PART = 2048 // so that driving does not wait long behind it
        const val SMALL = 64
        const val CONFIRM = 16384
        const val WINDOW = 4
        const val SILENCE = 10_000_000_000L
    }
}
