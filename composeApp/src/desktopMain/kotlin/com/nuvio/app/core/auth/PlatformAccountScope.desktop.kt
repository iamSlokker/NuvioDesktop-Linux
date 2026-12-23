package com.nuvio.app.core.auth

import com.nuvio.app.core.storage.DesktopAccountSlots

internal actual object PlatformAccountScope {
    actual fun onAuthenticated(userId: String, isGuest: Boolean): Boolean =
        DesktopAccountSlots.onAuthenticated(userId) { newFolder ->
            if (isGuest) AuthStorage.saveAnonymousUserIdIn(newFolder, userId)
        }

    actual fun onSignedOut(erase: Boolean): Boolean = DesktopAccountSlots.onSignedOut(erase)

    actual fun onServerSwitch() = DesktopAccountSlots.onServerSwitch()
}
