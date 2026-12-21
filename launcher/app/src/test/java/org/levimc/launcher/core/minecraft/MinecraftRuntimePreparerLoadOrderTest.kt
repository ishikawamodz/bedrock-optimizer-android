package org.levimc.launcher.core.minecraft

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class MinecraftRuntimePreparerLoadOrderTest {

    @Test
    fun mallocRedirectSequencePreloadsMaesdkAndPlayFabBeforeMallocRedirectAndMinecraftPe() {
        val sequence = MinecraftRuntimePreparer.mallocRedirectLibrarySequence()
        val names = sequence.map { it.name }

        assertEquals(
            listOf(
                "maesdk",
                "PlayFabMultiplayer",
                "MallocRedirect",
                "fmod",
                "MediaDecoders_Android",
                "HttpClient.Android",
                "minecraftpe"
            ),
            names
        )

        val maesdkIndex = names.indexOf("maesdk")
        val playFabIndex = names.indexOf("PlayFabMultiplayer")
        val mallocRedirectIndex = names.indexOf("MallocRedirect")
        val minecraftPeIndex = names.indexOf("minecraftpe")

        assertTrue("maesdk must precede MallocRedirect", maesdkIndex < mallocRedirectIndex)
        assertTrue("PlayFabMultiplayer must precede MallocRedirect", playFabIndex < mallocRedirectIndex)
        assertTrue("maesdk must precede minecraftpe", maesdkIndex < minecraftPeIndex)
        assertTrue("PlayFabMultiplayer must precede minecraftpe", playFabIndex < minecraftPeIndex)
        assertTrue("MallocRedirect must precede minecraftpe", mallocRedirectIndex < minecraftPeIndex)

        val stepsByName = sequence.associateBy { it.name }
        assertEquals(52, stepsByName.getValue("maesdk").progress)
        assertTrue(stepsByName.getValue("maesdk").required)
        assertEquals(54, stepsByName.getValue("PlayFabMultiplayer").progress)
        assertTrue(stepsByName.getValue("PlayFabMultiplayer").required)
        assertEquals(56, stepsByName.getValue("MallocRedirect").progress)
        assertFalse(stepsByName.getValue("MallocRedirect").required)
        assertTrue(stepsByName.getValue("MallocRedirect").optionalInCache)
        assertEquals(60, stepsByName.getValue("fmod").progress)
        assertEquals(64, stepsByName.getValue("MediaDecoders_Android").progress)
        assertEquals(68, stepsByName.getValue("HttpClient.Android").progress)
        assertEquals(72, stepsByName.getValue("minecraftpe").progress)
        assertTrue(stepsByName.getValue("minecraftpe").required)

        // Progress values must strictly increase across the sequence.
        val progresses = sequence.map { it.progress }
        assertEquals(progresses.sorted(), progresses)
        assertEquals(progresses.size, progresses.distinct().size)
    }
}
