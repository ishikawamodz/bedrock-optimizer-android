package org.levimc.launcher.util;

import org.junit.After;
import org.junit.Test;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotEquals;
import static org.junit.Assert.assertTrue;

public class GithubReleaseUpdaterTest {

    @After
    public void tearDown() {
        GithubReleaseUpdater.resetSessionDismissed();
    }

    @Test
    public void defaultRepositoryTargetsBedrockOptimizerAndroid() {
        assertEquals("ishikawamodz", GithubReleaseUpdater.DEFAULT_OWNER);
        assertEquals("bedrock-optimizer-android", GithubReleaseUpdater.DEFAULT_REPO);
        assertNotEquals("LiteLDev", GithubReleaseUpdater.DEFAULT_OWNER);
        assertNotEquals("LeviLauncher-Android", GithubReleaseUpdater.DEFAULT_REPO);

        GithubReleaseUpdater updater = new GithubReleaseUpdater(null, null);
        assertEquals("ishikawamodz", updater.getOwner());
        assertEquals("bedrock-optimizer-android", updater.getRepo());
    }

    @Test
    public void flavorSuffixVersionComparisonWorksAccurately() {
        assertEquals("0.4.1", GithubReleaseUpdater.normalizeVersion("0.4.1-client"));
        assertEquals("0.4.1", GithubReleaseUpdater.normalizeVersion("0.4.1-host"));
        assertEquals("0.4.1", GithubReleaseUpdater.normalizeVersion("v0.4.1"));

        assertFalse("0.4.1-client vs v0.4.1 should not trigger update",
                GithubReleaseUpdater.isUpdateAvailable("v0.4.1", "0.4.1-client"));
        assertFalse("0.4.1-host vs v0.4.1 should not trigger update",
                GithubReleaseUpdater.isUpdateAvailable("v0.4.1", "0.4.1-host"));
        assertTrue("0.4.1-host vs v0.5.0 should report update available",
                GithubReleaseUpdater.isUpdateAvailable("v0.5.0", "0.4.1-host"));
        assertFalse("0.4.1-client vs v0.4.0 should not trigger update",
                GithubReleaseUpdater.isUpdateAvailable("v0.4.0", "0.4.1-client"));
        assertEquals(0, GithubReleaseUpdater.compareVersion("v0.4.1", "0.4.1-client"));
        assertEquals(1, GithubReleaseUpdater.compareVersion("v0.5.0", "0.4.1-host"));
        assertEquals(-1, GithubReleaseUpdater.compareVersion("v0.4.0", "0.4.1-client"));
    }

    @Test
    public void sessionDismissFlagPersistsAcrossRecreatedActivities() {
        assertFalse(GithubReleaseUpdater.isSessionDismissed());
        GithubReleaseUpdater.markSessionDismissed();
        assertTrue(GithubReleaseUpdater.isSessionDismissed());
    }
}
