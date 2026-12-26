package com.remotecontrol.android

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import org.json.JSONObject
import java.io.BufferedReader
import java.io.InputStreamReader
import java.net.HttpURLConnection
import java.net.URL

data class ReleaseUpdateInfo(
    val tagName: String,
    val releaseName: String,
    val body: String,
    val htmlUrl: String,
    val apkDownloadUrl: String,
    val publishedAt: String
)

object UpdateChecker {
    private const val LATEST_API =
        "https://api.github.com/repos/qihaiqianqiu777/RemoteControl/releases/latest"
    private const val RELEASES_PAGE =
        "https://github.com/qihaiqianqiu777/RemoteControl/releases"

    @Volatile
    private var cachedUpdate: ReleaseUpdateInfo? = null

    fun currentVersion(activity: Activity): String {
        return try {
            @Suppress("DEPRECATION")
            val pInfo = activity.packageManager.getPackageInfo(activity.packageName, 0)
            pInfo.versionName ?: "2.2.0"
        } catch (_: Exception) {
            "2.2.0"
        }
    }

    fun getCachedUpdate(): ReleaseUpdateInfo? = cachedUpdate

    fun isNewerVersion(latestTag: String, currentVer: String): Boolean {
        val l = parseSemver(latestTag)
        val c = parseSemver(currentVer)
        val n = maxOf(l.size, c.size)
        for (i in 0 until n) {
            val lv = if (i < l.size) l[i] else 0
            val cv = if (i < c.size) c[i] else 0
            if (lv != cv) return lv > cv
        }
        return false
    }

    private fun parseSemver(raw: String): List<Int> {
        var clean = raw.trim()
        if (clean.startsWith("v", ignoreCase = true)) {
            clean = clean.substring(1)
        }
        val dash = clean.indexOf('-')
        if (dash >= 0) clean = clean.substring(0, dash)
        val plus = clean.indexOf('+')
        if (plus >= 0) clean = clean.substring(0, plus)
        val parts = clean.split('.').map { it.toIntOrNull() ?: 0 }.toMutableList()
        while (parts.size < 3) parts.add(0)
        return parts
    }

    fun check(
        activity: Activity,
        silent: Boolean,
        onNewVersionFound: ((ReleaseUpdateInfo) -> Unit)? = null
    ) {
        val curVer = currentVersion(activity)
        AppLogger.i("Update", "开始检查更新 (当前 v$curVer, silent=$silent)")
        if (!silent) {
            Toast.makeText(activity, "正在检查更新...", Toast.LENGTH_SHORT).show()
        }

        Thread {
            val mainHandler = Handler(Looper.getMainLooper())
            try {
                val conn = (URL(LATEST_API).openConnection() as HttpURLConnection).apply {
                    requestMethod = "GET"
                    connectTimeout = 8000
                    readTimeout = 10000
                    setRequestProperty("Accept", "application/vnd.github+json")
                    setRequestProperty("User-Agent", "RemoteControl-Android/$curVer")
                }

                val code = conn.responseCode
                if (code != 200) {
                    AppLogger.w("Update", "检查更新失败: HTTP $code")
                    conn.disconnect()
                    if (!silent) {
                        val msg = when (code) {
                            403 -> "GitHub API 请求频率受限（HTTP 403），请稍后再试或直接打开 Releases 页面。"
                            404 -> "仓库尚未发布正式 Release（HTTP 404）。"
                            else -> "服务器返回状态码 HTTP $code"
                        }
                        mainHandler.post { showErrorDialog(activity, msg) }
                    }
                    return@Thread
                }

                val bodyText = BufferedReader(InputStreamReader(conn.inputStream, Charsets.UTF_8)).use {
                    it.readText()
                }
                conn.disconnect()

                val obj = JSONObject(bodyText)
                val tagName = obj.optString("tag_name", "").trim()
                val releaseName = obj.optString("name", "").trim()
                val notes = obj.optString("body", "").trim()
                val htmlUrl = obj.optString("html_url", RELEASES_PAGE).ifBlank { RELEASES_PAGE }
                val publishedAt = obj.optString("published_at", "").take(10)

                var apkUrl = ""
                val assets = obj.optJSONArray("assets")
                if (assets != null) {
                    for (i in 0 until assets.length()) {
                        val asset = assets.optJSONObject(i) ?: continue
                        val name = asset.optString("name", "")
                        val dl = asset.optString("browser_download_url", "")
                        if (dl.isNotBlank() && name.endsWith(".apk", ignoreCase = true)) {
                            apkUrl = dl
                            break
                        }
                    }
                }
                if (apkUrl.isBlank()) apkUrl = htmlUrl

                val info = ReleaseUpdateInfo(
                    tagName = tagName,
                    releaseName = releaseName,
                    body = notes,
                    htmlUrl = htmlUrl,
                    apkDownloadUrl = apkUrl,
                    publishedAt = publishedAt
                )

                mainHandler.post {
                    if (activity.isFinishing || activity.isDestroyed) return@post
                    if (tagName.isNotBlank() && isNewerVersion(tagName, curVer)) {
                        AppLogger.i("Update", "发现新版本 $tagName (当前 v$curVer)")
                        cachedUpdate = info
                        onNewVersionFound?.invoke(info)
                        if (!silent) {
                            showUpdateDialog(activity, info)
                        }
                    } else {
                        cachedUpdate = null
                        if (!silent) {
                            AlertDialog.Builder(activity)
                                .setTitle("已是最新版本")
                                .setMessage("当前版本：v$curVer\nGitHub 最新版本：${tagName.ifBlank { "未知" }}")
                                .setNeutralButton("查看发布页") { _, _ -> openUrl(activity, RELEASES_PAGE) }
                                .setPositiveButton("好的", null)
                                .show()
                        }
                    }
                }
            } catch (e: Exception) {
                AppLogger.e("Update", "检查更新请求异常", e)
                if (!silent) {
                    mainHandler.post {
                        if (activity.isFinishing || activity.isDestroyed) return@post
                        showErrorDialog(activity, e.message ?: "网络连接失败")
                    }
                }
            }
        }.start()
    }

    fun showUpdateDialog(activity: Activity, info: ReleaseUpdateInfo) {
        val curVer = currentVersion(activity)
        val notes = info.body.ifBlank { "（该版本未填写更新说明）" }
        val dateLine = if (info.publishedAt.isNotBlank()) "\n发布日期：${info.publishedAt}" else ""
        AlertDialog.Builder(activity)
            .setTitle("发现新版本 ${info.tagName}")
            .setMessage("当前版本：v$curVer  →  最新：${info.tagName}$dateLine\n\n更新内容：\n$notes")
            .setPositiveButton("下载新版 APK") { _, _ -> openUrl(activity, info.apkDownloadUrl) }
            .setNeutralButton("查看发布页") { _, _ -> openUrl(activity, info.htmlUrl) }
            .setNegativeButton("稍后再说", null)
            .show()
    }

    private fun showErrorDialog(activity: Activity, detail: String) {
        AlertDialog.Builder(activity)
            .setTitle("检查更新失败")
            .setMessage("暂时无法获取 GitHub 最新版本：\n$detail")
            .setPositiveButton("打开 Releases 页面") { _, _ -> openUrl(activity, RELEASES_PAGE) }
            .setNegativeButton("关闭", null)
            .show()
    }

    private fun openUrl(activity: Activity, url: String) {
        try {
            activity.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(url)))
        } catch (_: Exception) {
            Toast.makeText(activity, "无法打开浏览器：$url", Toast.LENGTH_LONG).show()
        }
    }
}
