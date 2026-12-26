package com.drivemate.app.update

import android.content.Context
import java.io.IOException
import java.security.KeyFactory
import java.security.Signature
import java.security.spec.X509EncodedKeySpec
import java.util.Base64

/**
 * Whether a list of maps really comes from DriveMate. The lists hold the SHA-256 of every file, so whoever can change a list can change a
 * map; the signature (ECDSA P-256 with SHA-256, made by Drivemate-map's publish.py) is beside each list as "<list>.sig".
 *
 * A signature that is wrong is never accepted. A list with none is, until this phone has seen a signed one: from then on every list must
 * be signed, so that leaving the signature out is no way round it.
 */
class ListTrust(private val wasSigned: () -> Boolean = { false }, private val nowSigned: () -> Unit = {}, private val key: String = PUBLIC_KEY) {
    constructor(context: Context) : this(
        { context.getSharedPreferences("map-lists", Context.MODE_PRIVATE).getBoolean("signed", false) },
        { context.getSharedPreferences("map-lists", Context.MODE_PRIVATE).edit().putBoolean("signed", true).apply() },
    )

    /** [signature]: the text of the ".sig" file, or null when there is none to be had. Throws when the list is not to be used. */
    fun check(list: ByteArray, signature: String?) {
        if (signature == null) {
            if (wasSigned()) throw IOException("The list of maps has no signature this time, so it is not used. Your maps still work.")
            return
        }
        val good = runCatching {
            val k = KeyFactory.getInstance("EC").generatePublic(X509EncodedKeySpec(Base64.getDecoder().decode(key)))
            Signature.getInstance("SHA256withECDSA").run { initVerify(k); update(list); verify(Base64.getDecoder().decode(signature.trim())) }
        }.getOrDefault(false)
        if (!good) throw IOException("The list of maps does not have DriveMate's signature, so it is not used. Your maps still work.")
        if (!wasSigned()) nowSigned()
    }

    companion object {
        /** The other half of the key in Drivemate-map's tools/map-catalog-public.pem. Not a secret. */
        const val PUBLIC_KEY = "MFkwEwYHKoZIzj0CAQYIKoZIzj0DAQcDQgAEdj83FF99QEZMNylg3k/DHWAlkCHe4vwDbsvz/UB+uPHz8uD60+bqBIdxuu3DULAOwPZ5tqaNmzUQp+62nHVybQ=="
    }
}
