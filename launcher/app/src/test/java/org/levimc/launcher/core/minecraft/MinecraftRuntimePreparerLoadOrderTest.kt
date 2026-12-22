package org.levimc.launcher.core.minecraft

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class MinecraftRuntimePreparerLoadOrderTest {

    @Test
    fun mallocRedirectSequenceLoadsMallocRedirectFirstAndHttpClientBeforePlayFab() {
        val sequence = MinecraftRuntimePreparer.mallocRedirectLibrarySequence()
        val names = sequence.map { it.name }

        assertEquals(
            listOf(
                "MallocRedirect",
                "HttpClient.Android",
                "maesdk",
                "PlayFabMultiplayer",
                "fmod",
                "MediaDecoders_Android",
                "minecraftpe"
            ),
            names
        )

        val mallocRedirectIndex = names.indexOf("MallocRedirect")
        val httpClientIndex = names.indexOf("HttpClient.Android")
        val maesdkIndex = names.indexOf("maesdk")
        val playFabIndex = names.indexOf("PlayFabMultiplayer")
        val minecraftPeIndex = names.indexOf("minecraftpe")

        assertEquals("MallocRedirect must be first", 0, mallocRedirectIndex)
        assertEquals("minecraftpe must be last", names.lastIndex, minecraftPeIndex)
        assertTrue("HttpClient.Android must precede PlayFabMultiplayer", httpClientIndex < playFabIndex)
        assertTrue("MallocRedirect must precede HttpClient.Android", mallocRedirectIndex < httpClientIndex)
        assertTrue("MallocRedirect must precede maesdk", mallocRedirectIndex < maesdkIndex)
        assertTrue("MallocRedirect must precede PlayFabMultiplayer", mallocRedirectIndex < playFabIndex)
        assertTrue("PlayFabMultiplayer must precede minecraftpe", playFabIndex < minecraftPeIndex)

        val stepsByName = sequence.associateBy { it.name }
        assertEquals(52, stepsByName.getValue("MallocRedirect").progress)
        assertFalse(stepsByName.getValue("MallocRedirect").required)
        assertTrue(stepsByName.getValue("MallocRedirect").optionalInCache)
        assertEquals(56, stepsByName.getValue("HttpClient.Android").progress)
        assertTrue(stepsByName.getValue("HttpClient.Android").required)
        assertEquals(60, stepsByName.getValue("maesdk").progress)
        assertTrue(stepsByName.getValue("maesdk").required)
        assertEquals(64, stepsByName.getValue("PlayFabMultiplayer").progress)
        assertTrue(stepsByName.getValue("PlayFabMultiplayer").required)
        assertEquals(66, stepsByName.getValue("fmod").progress)
        assertTrue(stepsByName.getValue("fmod").required)
        assertEquals(69, stepsByName.getValue("MediaDecoders_Android").progress)
        assertTrue(stepsByName.getValue("MediaDecoders_Android").required)
        assertEquals(72, stepsByName.getValue("minecraftpe").progress)
        assertTrue(stepsByName.getValue("minecraftpe").required)

        // Progress values must strictly increase across the sequence.
        val progresses = sequence.map { it.progress }
        assertEquals(progresses.sorted(), progresses)
        assertEquals(progresses.size, progresses.distinct().size)
    }

    @Test
    fun pairipPreloadSequenceConfiguresVmRunnerThenDlopenGlobalThenSystemLoad() {
        val callOrder = mutableListOf<String>()

        val stages = MinecraftRuntimePreparer.executePairipPreloadSequence(
            configureVmRunner = { callOrder.add("configure") },
            dlopenGlobal = {
                callOrder.add("dlopenGlobal")
                null
            },
            systemLoad = { callOrder.add("systemLoad") }
        )

        assertEquals(listOf("configure", "dlopenGlobal", "systemLoad"), callOrder)
        assertEquals(
            listOf(
                MinecraftRuntimePreparer.PairipPreloadStage.CONFIGURE_VM_RUNNER,
                MinecraftRuntimePreparer.PairipPreloadStage.DLOPEN_GLOBAL,
                MinecraftRuntimePreparer.PairipPreloadStage.SYSTEM_LOAD_JNI_ONLOAD
            ),
            stages
        )
    }

    @Test
    fun pairipPreloadSequenceAbortsBeforeSystemLoadWhenDlopenFails() {
        val callOrder = mutableListOf<String>()

        try {
            MinecraftRuntimePreparer.executePairipPreloadSequence(
                configureVmRunner = { callOrder.add("configure") },
                dlopenGlobal = {
                    callOrder.add("dlopenGlobal")
                    "dlopen failed"
                },
                systemLoad = { callOrder.add("systemLoad") }
            )
            org.junit.Assert.fail("Expected UnsatisfiedLinkError when dlopenGlobal returns an error")
        } catch (expected: UnsatisfiedLinkError) {
            assertTrue(expected.message.orEmpty().contains("dlopen failed"))
        }

        assertEquals(listOf("configure", "dlopenGlobal"), callOrder)
    }

    @Test
    fun pairipPreloadSequenceWrapsSystemLoadFailureAsUnsatisfiedLinkError() {
        val cause = UnsatisfiedLinkError("JNI_OnLoad failed")
        try {
            MinecraftRuntimePreparer.executePairipPreloadSequence(
                configureVmRunner = {},
                dlopenGlobal = { null },
                systemLoad = { throw cause }
            )
            org.junit.Assert.fail("Expected UnsatisfiedLinkError when systemLoad throws")
        } catch (expected: UnsatisfiedLinkError) {
            assertTrue(expected.message.orEmpty().contains("JNI_OnLoad failed"))
            assertEquals(cause, expected.cause)
        }
    }
}
