package com.drivemate.app.online

import org.json.JSONObject
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder

/** Small HTTPS helpers for the online providers. Keys go in the address as the providers ask; never logged. */
internal object Http {
    class Refused(val code: Int, message: String) : IOException(message)

    fun enc(s: String): String = URLEncoder.encode(s, "UTF-8").replace("+", "%20")

    fun get(url: String, timeoutMs: Int = 8000): JSONObject = JSONObject(String(call(url, null, timeoutMs), Charsets.UTF_8))

    fun bytes(url: String, timeoutMs: Int = 8000): ByteArray = call(url, null, timeoutMs, "*/*")

    fun post(url: String, body: JSONObject, timeoutMs: Int = 12000): JSONObject =
        JSONObject(String(call(url, body.toString(), timeoutMs), Charsets.UTF_8))

    private fun call(url: String, body: String?, timeoutMs: Int, accept: String = "application/json"): ByteArray {
        val c = URL(url).openConnection() as HttpURLConnection
        c.connectTimeout = timeoutMs
        c.readTimeout = timeoutMs
        c.setRequestProperty("User-Agent", "DriveMate-Android/0.1")
        c.setRequestProperty("Accept", accept)
        try {
            if (body != null) {
                c.requestMethod = "POST"
                c.doOutput = true
                c.setRequestProperty("Content-Type", "application/json")
                c.outputStream.use { it.write(body.toByteArray(Charsets.UTF_8)) }
            }
            val code = c.responseCode
            if (code !in 200..299) {
                throw when (code) {
                    401, 403 -> Refused(code, "The key was not accepted")
                    429 -> Refused(code, "Too many requests for this key just now")
                    else -> Refused(code, "The service answered $code")
                }
            }
            return c.inputStream.use { it.readBytes() }
        } catch (e: Refused) {
            throw e
        } catch (e: IOException) {
            throw IOException("No answer: check the signal", e) // Android's own words name servers and sockets
        } finally {
            c.disconnect()
        }
    }
}
