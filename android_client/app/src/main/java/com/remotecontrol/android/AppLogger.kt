package com.remotecontrol.android

import android.content.Context
import android.os.Build
import android.util.Log
import java.io.File
import java.text.SimpleDateFormat
import java.util.ArrayDeque
import java.util.Date
import java.util.Locale

enum class LogLevel(val tag: String) {
    INFO("INFO"),
    WARN("WARN"),
    ERROR("ERROR")
}

data class LogEntry(
    val timestamp: String,
    val level: LogLevel,
    val module: String,
    val message: String
) {
    fun formatLine(): String = "$timestamp [${level.tag}] [$module] $message"
}

/**
 * Thread-safe persistent ring-buffer logger for Android.
 * Automatically masks pairing secrets and drop tokens before storing or exporting.
 */
object AppLogger {
    private const val MAX_MEMORY_ENTRIES = 500
    private const val MAX_FILE_BYTES = 512L * 1024L
    private const val KEEP_FILE_BYTES = 256 * 1024

    private val lock = Any()
    private val entries = ArrayDeque<LogEntry>(MAX_MEMORY_ENTRIES)
    private var logFile: File? = null
    private var initialized = false
    private val timeFmt = SimpleDateFormat("MM-dd HH:mm:ss.SSS", Locale.US)

    private val secretRegex = Regex("([?&](?:secret|t|token|password)=)([^&\\s]+)", RegexOption.IGNORE_CASE)

    fun init(context: Context) {
        synchronized(lock) {
            if (initialized) return
            val dir = File(context.applicationContext.filesDir, "logs")
            if (!dir.exists()) dir.mkdirs()
            val file = File(dir, "remotecontrol.log")
            logFile = file
            initialized = true

            // Restore tail from previous sessions
            if (file.exists() && file.length() > 0) {
                try {
                    val lines = file.readLines(Charsets.UTF_8)
                    val start = (lines.size - 250).coerceAtLeast(0)
                    for (idx in start until lines.size) {
                        parseLine(lines[idx])?.let { appendMemoryLocked(it) }
                    }
                } catch (_: Exception) {
                }
            }
        }
        i("App", "启动客户端 (${Build.MANUFACTURER} ${Build.MODEL}, Android ${Build.VERSION.RELEASE})")
    }

    fun i(module: String, message: String) = log(LogLevel.INFO, module, message)

    fun w(module: String, message: String) = log(LogLevel.WARN, module, message)

    fun e(module: String, message: String, error: Throwable? = null) {
        val full = if (error != null) {
            val detail = error.message?.takeIf { it.isNotBlank() } ?: error.javaClass.simpleName
            "$message ($detail)"
        } else {
            message
        }
        log(LogLevel.ERROR, module, full)
    }

    fun log(level: LogLevel, module: String, rawMessage: String) {
        val safeMsg = maskSecrets(rawMessage.replace('\n', ' ').trim())
        val ts = synchronized(lock) { timeFmt.format(Date()) }
        val entry = LogEntry(ts, level, module, safeMsg)

        when (level) {
            LogLevel.INFO -> Log.i("RC/$module", safeMsg)
            LogLevel.WARN -> Log.w("RC/$module", safeMsg)
            LogLevel.ERROR -> Log.e("RC/$module", safeMsg)
        }

        synchronized(lock) {
            appendMemoryLocked(entry)
            appendFileLocked(entry.formatLine())
        }
    }

    fun getEntries(errorsOnly: Boolean = false): List<LogEntry> {
        synchronized(lock) {
            return if (errorsOnly) {
                entries.filter { it.level == LogLevel.ERROR || it.level == LogLevel.WARN }
            } else {
                entries.toList()
            }
        }
    }

    fun countErrors(): Int {
        synchronized(lock) {
            return entries.count { it.level == LogLevel.ERROR }
        }
    }

    fun fileSizeBytes(): Long {
        synchronized(lock) {
            return logFile?.takeIf { it.exists() }?.length() ?: 0L
        }
    }

    fun exportText(errorsOnly: Boolean = false): String {
        val list = getEntries(errorsOnly)
        if (list.isEmpty()) return "（暂无运行日志）"
        val sb = StringBuilder()
        sb.append("RemoteControl Android 运行日志\n")
        sb.append("设备: ").append(Build.MANUFACTURER).append(' ').append(Build.MODEL)
            .append(" (Android ").append(Build.VERSION.RELEASE).append(")\n")
        sb.append("条目数: ").append(list.size).append("\n\n")
        for (item in list) {
            sb.append(item.formatLine()).append('\n')
        }
        return sb.toString()
    }

    fun clear() {
        synchronized(lock) {
            entries.clear()
            try {
                logFile?.writeText("", Charsets.UTF_8)
            } catch (_: Exception) {
            }
        }
    }

    private fun maskSecrets(input: String): String {
        return secretRegex.replace(input) { m -> "${m.groupValues[1]}***" }
    }

    private fun appendMemoryLocked(entry: LogEntry) {
        while (entries.size >= MAX_MEMORY_ENTRIES) {
            entries.removeFirst()
        }
        entries.addLast(entry)
    }

    private fun appendFileLocked(line: String) {
        val file = logFile ?: return
        try {
            if (file.exists() && file.length() > MAX_FILE_BYTES) {
                val bytes = file.readBytes()
                val keepStart = (bytes.size - KEEP_FILE_BYTES).coerceAtLeast(0)
                file.writeBytes(bytes.copyOfRange(keepStart, bytes.size))
            }
            file.appendText("$line\n", Charsets.UTF_8)
        } catch (_: Exception) {
        }
    }

    private fun parseLine(line: String): LogEntry? {
        val trimmed = line.trim()
        if (trimmed.isEmpty()) return null
        val firstBracket = trimmed.indexOf(" [")
        if (firstBracket <= 0) {
            return LogEntry("", LogLevel.INFO, "Log", trimmed)
        }
        val ts = trimmed.substring(0, firstBracket)
        val rest = trimmed.substring(firstBracket + 2)
        val levelEnd = rest.indexOf("] [")
        if (levelEnd <= 0) {
            return LogEntry(ts, LogLevel.INFO, "Log", rest)
        }
        val levelTag = rest.substring(0, levelEnd)
        val level = when (levelTag) {
            "ERROR" -> LogLevel.ERROR
            "WARN" -> LogLevel.WARN
            else -> LogLevel.INFO
        }
        val afterLevel = rest.substring(levelEnd + 3)
        val modEnd = afterLevel.indexOf("] ")
        if (modEnd <= 0) {
            return LogEntry(ts, level, "Log", afterLevel)
        }
        val mod = afterLevel.substring(0, modEnd)
        val msg = afterLevel.substring(modEnd + 2)
        return LogEntry(ts, level, mod, msg)
    }
}
