// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"os"
	"path/filepath"
	"slices"
	"strings"
	"testing"
)

// The list has the containers of the firmware's apps and no other's, whenever it is made.
func TestFirmwareApps(t *testing.T) {
	root := t.TempDir()
	staged := filepath.Join(root, "private/var/staged_system_apps")
	bundles := filepath.Join(root, "private/var/containers/Bundle/Application")
	placeholders := filepath.Join(root, "System/Library/AppPlaceholders")
	list := func() []string {
		t.Helper()
		b, err := os.ReadFile(filepath.Join(root, firmwareAppsFile))
		if err != nil {
			t.Fatal(err)
		}
		if len(b) > 0 && !strings.HasSuffix(string(b), "\n") {
			t.Fatalf("no end to the last line: %q", b)
		}
		return strings.Fields(string(b))
	}
	stage := func() {
		t.Helper()
		if err := stageSystemApps(root); err != nil {
			t.Fatal(err)
		}
	}
	container := func(id string) string { return filepath.Base(existingBundleContainers(bundles)[id]) }
	install := func(app, id string) string {
		t.Helper()
		src := filepath.Join(root, "new", app)
		writeTestApp(t, src, id, "1")
		if err := stageIntoBundleContainer(src, bundles, id, map[string]string{}); err != nil {
			t.Fatal(err)
		}
		return container(id)
	}
	for app, id := range map[string]string{"MobileMail.app": "com.apple.mobilemail", "MobileCal.app": "com.apple.mobilecal"} {
		writeTestApp(t, filepath.Join(placeholders, app), id, "1")
	}

	// A root that is made now: the app that is staged, and not one a user has installed.
	other := install("Other.app", "com.example.other")
	writeTestApp(t, filepath.Join(staged, "MobileMail.app"), "com.apple.mobilemail", "1")
	stage()
	mail := container("com.apple.mobilemail")
	if got := list(); !slices.Equal(got, []string{mail}) {
		t.Fatalf("list = %v, want Mail's %s only (not %s)", got, mail, other)
	}
	// Later an app comes that calls itself one of the firmware's.
	false1 := install("MobileCal.app", "com.apple.mobilecal")
	stage()
	if got := list(); slices.Contains(got, false1) || len(got) != 1 {
		t.Fatalf("list = %v has an app that was installed", got)
	}
	if err := os.RemoveAll(filepath.Join(bundles, false1)); err != nil {
		t.Fatal(err)
	}
	// A new version of the firmware brings one more.
	writeTestApp(t, filepath.Join(staged, "MobileCal.app"), "com.apple.mobilecal", "2")
	stage()
	if got, want := list(), []string{mail, container("com.apple.mobilecal")}; !slices.Equal(got, want) {
		t.Fatalf("list = %v, want %v", got, want)
	}
	// A root from before there was a list: by placeholder, name and identifier.
	if err := os.Remove(filepath.Join(root, firmwareAppsFile)); err != nil {
		t.Fatal(err)
	}
	stage()
	got := list()
	slices.Sort(got)
	want := []string{mail, container("com.apple.mobilecal")}
	slices.Sort(want)
	if !slices.Equal(got, want) {
		t.Fatalf("list of an older root = %v, want %v", got, want)
	}
}
