package com.nuvio.app.core.auth

import com.nuvio.app.core.storage.DesktopAccountSlots
import com.nuvio.app.core.storage.DesktopStorage
import java.nio.file.Path

internal actual object AuthStorage {
    private const val StoreName = "nuvio_auth"
    private const val AnonymousUserIdKey = "anonymous_user_id"
    private val store = DesktopStorage.store(StoreName)

    /**
     * The guest this folder belongs to. An id found in an account's folder is a leftover from when choosing
     * "Continue without account" after an expired session wrote it there; following it would restart Nuvio
     * out of that account on every launch.
     */
    actual fun loadAnonymousUserId(): String? =
        store.getString(AnonymousUserIdKey)?.takeIf(DesktopAccountSlots::isActiveFolderOpenTo)

    actual fun saveAnonymousUserId(userId: String) {
        store.putString(AnonymousUserIdKey, userId)
    }

    /** Leaves the guest's id in [folder], the account folder the next launch will use. */
    fun saveAnonymousUserIdIn(folder: Path, userId: String) {
        DesktopStorage.Store(folder.resolve("$StoreName.properties")).apply {
            putString(AnonymousUserIdKey, userId)
            flush()
        }
    }

    actual fun clearAnonymousUserId() {
        store.remove(AnonymousUserIdKey)
    }
}
