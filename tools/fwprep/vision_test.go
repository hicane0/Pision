// SPDX-License-Identifier: GPL-3.0-or-later

package main

import (
	"bytes"
	"encoding/binary"
	"encoding/hex"
	"os"
	"path/filepath"
	"slices"
	"testing"

	"github.com/blacktop/go-plist"
)

// A visionOS root: SystemVersion.plist naming xrOS, and the firmware's launchd job cache.
func visionRoot(t *testing.T, jobs map[string]any) string {
	t.Helper()
	root := t.TempDir()
	sv := filepath.Join(root, "System/Library/CoreServices")
	xpc := filepath.Join(root, "System/Library/xpc")
	for _, d := range []string{sv, xpc} {
		if err := os.MkdirAll(d, 0o755); err != nil {
			t.Fatal(err)
		}
	}
	if err := writePlist(filepath.Join(sv, "SystemVersion.plist"), map[string]any{
		"ProductName": visionProductName, "ProductVersion": "27.3", "ProductBuildVersion": "24N311"}); err != nil {
		t.Fatal(err)
	}
	if jobs != nil {
		if err := writePlist(filepath.Join(xpc, "launchd.plist"), map[string]any{"LaunchDaemons": jobs}); err != nil {
			t.Fatal(err)
		}
	}
	return root
}

func TestVisionFirmwareMembers(t *testing.T) {
	fw, ok := firmwares[visionDevice]
	if !ok {
		t.Fatalf("no firmware for %s", visionDevice)
	}
	// No cryptexes: the device tree, then the System volume, read in place.
	want := []ipswMember{
		{deviceTreeDir + "DeviceTree.n301ap.im4p", 47085, false},
		{"141-78498-077.dmg.aea", 12482248704, true},
	}
	if got := fw.members(); !slices.Equal(got, want) {
		t.Fatalf("members = %v, want %v", got, want)
	}
	if fw.cryptexImage != "" || fw.appCryptexImage != "" {
		t.Fatalf("visionOS 27.3 has no cryptexes: %+v", fw)
	}
}

func TestWriteIdentityVision(t *testing.T) {
	root := visionRoot(t, nil)
	dir := filepath.Join(root, registryDir)
	if err := os.MkdirAll(dir, 0o755); err != nil {
		t.Fatal(err)
	}
	dt := identityTree(map[string]string{"model": visionDevice, "compatible": "N301AP", "target-type": "N301"})
	if err := writeIdentity(dir, dt); err != nil {
		t.Fatal(err)
	}
	b, err := os.ReadFile(filepath.Join(dir, identityFile))
	if err != nil {
		t.Fatal(err)
	}
	want := "machine=RealityDevice14,1\nboard=N301AP\ntarget_type=N301\nhostname=Apple-Vision-Pro\n" +
		"os_version=27.3\nos_build=24N311\npanel_width=2560\npanel_height=1440\npanel_ppi=264\n"
	if string(b) != want {
		t.Fatalf("identity =\n%s\nwant\n%s", b, want)
	}
}

func TestVisionPanelIs16By9AtScale(t *testing.T) {
	w, h := visionPanel[0], visionPanel[1]
	if w*9 != h*16 {
		t.Fatalf("panel %dx%d is not 16:9", w, h)
	}
	if w%visionDisplayScale != 0 || h%visionDisplayScale != 0 {
		t.Fatalf("panel %dx%d is not whole points at @%d", w, h, visionDisplayScale)
	}
	// The default visionOS window, 1280x720 points.
	if w/visionDisplayScale != 1280 || h/visionDisplayScale != 720 {
		t.Fatalf("panel is %dx%d points", w/visionDisplayScale, h/visionDisplayScale)
	}
	if p := visionPanel[2]; p < 120 || p > 1000 {
		t.Fatalf("ppi %d outside what ikernel accepts", p)
	}
}

func TestBuildRegistryVision(t *testing.T) {
	dt := &dtNode{
		props: []dtProp{
			{name: "name", value: []byte("device-tree\x00")},
			{name: "model", value: []byte(visionDevice + "\x00")},
			{name: "compatible", value: []byte("N301AP\x00RealityDevice14,1\x00AppleARM\x00")},
			{name: "chip-id", placeholder: true},
			{name: "board-id", placeholder: true},
			{name: "regulatory-model-number", placeholder: true},
		},
		children: []*dtNode{
			{props: []dtProp{{name: "name", value: []byte("chosen\x00")}}},
			{props: []dtProp{{name: "name", value: []byte("ane\x00")}}},
			{props: []dtProp{{name: "name", value: []byte("bora\x00")}}},
			{props: []dtProp{{name: "name", value: []byte("arm-io\x00")}}},
		},
	}
	reg := buildRegistry(dt, false)
	tree := findRegNode(reg, "device-tree")
	if tree == nil {
		t.Fatal("no device-tree node")
	}
	for k, want := range map[string][]byte{"chip-id": u32(0x8112), "board-id": u32(0x42), "regulatory-model-number": []byte("A2117\x00")} {
		v, _ := tree.props.get(k)
		if !bytes.Equal(v.(vData), want) {
			t.Errorf("%s = %x, want %x", k, v, want)
		}
	}
	chosen := findRegNode(reg, "chosen")
	if v, _ := chosen.props.get("display-scale"); !bytes.Equal(v.(vData), u32(2)) {
		t.Errorf("display-scale = %x, want 2", v)
	}
	// The phone's fuse state, for the activation the shell waits on.
	if v, _ := chosen.props.get("effective-production-status-ap"); v == nil {
		t.Error("no fuse state in chosen")
	}
	if findRegNode(reg, "ane") != nil {
		t.Error("the Neural Engine node is published")
	}
	// The R1's node: realitycoprocessorloaderd would wait for its driver.
	if findRegNode(reg, "bora") != nil {
		t.Error("the bora node is published")
	}
	// The display pipe the headset's tree lacks, with the framebuffer on it, for wakeboardd's
	// V201 backend.
	armio := findRegNode(reg, "arm-io")
	var disp0 *regNode
	for _, c := range armio.children {
		if c.name == "disp0" {
			disp0 = c
		}
	}
	if disp0 == nil {
		t.Fatal("no arm-io/disp0")
	}
	if v, _ := disp0.props.get("device_type"); !bytes.Equal(v.(vData), []byte("display-subsystem\x00")) {
		t.Errorf("disp0 device_type = %q", v)
	}
	if len(disp0.children) != 1 || disp0.children[0].class != "IOMobileFramebufferShim" {
		t.Errorf("disp0 children = %+v, want the framebuffer", disp0.children)
	}
	if pe := findRegNode(reg, "N301AP"); pe == nil || pe.class != "AppleARMPE" {
		t.Errorf("platform expert = %+v, want N301AP", pe)
	}
	if got := stampFor(dt); got != visionRegistryVersion {
		t.Errorf("stamp = %q", got)
	}
	// The phone's tables are not left behind for the next tree built.
	buildRegistry(&dtNode{props: []dtProp{{name: "name", value: []byte("device-tree\x00")}}}, false)
	if _, ok := deviceFills["board-id"]; ok {
		t.Error("vision fills kept for the phone")
	}
}

func TestIsVision(t *testing.T) {
	if !isVision(visionRoot(t, nil)) {
		t.Error("xrOS root not taken for visionOS")
	}
	if isVision(t.TempDir()) {
		t.Error("an empty root taken for visionOS")
	}
	for model, want := range map[string]bool{visionDevice: true, "RealityDevice17,1": true, "iPhone14,7": false, "": false} {
		if isVisionModel(model) != want {
			t.Errorf("isVisionModel(%q) = %v", model, !want)
		}
	}
}

// fwprep job leaves a visionOS root's job cache as the firmware has it but for the jobs
// visionDisabledLabels takes out and the environments visionJobEnvironment sets, and makes no
// disabled overrides.
func TestJobKeepsVisionLaunchd(t *testing.T) {
	jobs := map[string]any{
		"/System/Library/LaunchDaemons/com.apple.backboardd.plist": map[string]any{
			"Label": "com.apple.backboardd", "RunAtLoad": true, "KeepAlive": true},
		"/System/Library/LaunchDaemons/com.apple.fairplayd.A2.plist": map[string]any{
			"Label": "com.apple.fairplayd.A2", "RunAtLoad": true},
		"/System/Library/LaunchDaemons/com.apple.fairplayd.H2.plist": map[string]any{
			"Label": "com.apple.fairplayd.H2", "RunAtLoad": true, "KeepAlive": true},
		"/System/Library/LaunchDaemons/com.apple.lskdd.plist": map[string]any{
			"Label": "com.apple.lskdd", "MachServices": map[string]any{"com.apple.lskdd.xpc": true}},
		"/System/Library/LaunchDaemons/com.apple.fileindexerd.plist": map[string]any{
			"Label": "com.apple.fileindexerd", "MachServices": map[string]any{"com.apple.FileIndexer": true},
			"LaunchEvents": map[string]any{"com.apple.fsevents.matching": map[string]any{}}},
		"/System/Library/LaunchDaemons/com.apple.watchdogd.plist": map[string]any{
			"Label": "com.apple.watchdogd", "RunAtLoad": true, "KeepAlive": true},
		"/System/Library/LaunchDaemons/com.apple.wakeboardd.plist": map[string]any{
			"Label": "com.apple.wakeboardd", "RunAtLoad": true,
			"EnvironmentVariables": map[string]any{"#IfVariant": "HasInternalContent",
				"#Then": map[string]any{"OBJC_DEBUG_MISSING_POOLS": "FATAL"}}},
	}
	root := visionRoot(t, jobs)
	cache := filepath.Join(root, "System/Library/xpc/launchd.plist")
	before, err := os.ReadFile(cache)
	if err != nil {
		t.Fatal(err)
	}
	set := filepath.Join(root, "private/var/dirs_cleaner/old")
	if err := os.MkdirAll(set, 0o755); err != nil {
		t.Fatal(err)
	}
	// A root that an fwprep with a shorter list has prepared: the cache is made from .orig again.
	labels := visionDisabledLabels
	visionDisabledLabels = []string{"com.apple.watchdogd"}
	err = pruneVisionLaunchd(root)
	visionDisabledLabels = labels
	if err != nil {
		t.Fatal(err)
	}
	if err := jobCmd([]string{"-root", root}); err != nil {
		t.Fatal(err)
	}
	if orig, err := os.ReadFile(cache + ".orig"); err != nil || !bytes.Equal(orig, before) {
		t.Errorf("the firmware's job cache is not kept as .orig: %v", err)
	}
	var doc map[string]any
	b, err := os.ReadFile(cache)
	if err != nil {
		t.Fatal(err)
	}
	if _, err := plist.Unmarshal(b, &doc); err != nil {
		t.Fatal(err)
	}
	got := doc["LaunchDaemons"].(map[string]any)
	if _, ok := got["/System/Library/LaunchDaemons/com.apple.watchdogd.plist"]; ok {
		t.Error("watchdogd is still in the job cache")
	}
	if _, ok := got["/System/Library/LaunchDaemons/com.apple.fairplayd.H2.plist"]; ok {
		t.Error("fairplayd.H2 is still in the job cache")
	}
	if _, ok := got["/System/Library/LaunchDaemons/com.apple.lskdd.plist"]; ok {
		t.Error("lskdd is still in the job cache")
	}
	if _, ok := got["/System/Library/LaunchDaemons/com.apple.fileindexerd.plist"]; ok {
		t.Error("fileindexerd is still in the job cache")
	}
	bb, ok := got["/System/Library/LaunchDaemons/com.apple.backboardd.plist"].(map[string]any)
	if !ok || bb["RunAtLoad"] != true || bb["KeepAlive"] != true {
		t.Errorf("backboardd's job changed: %v", bb)
	}
	if _, ok := got["/System/Library/LaunchDaemons/com.apple.fairplayd.A2.plist"]; !ok {
		t.Error("a job not on the vision list was taken out")
	}
	wb, _ := got["/System/Library/LaunchDaemons/com.apple.wakeboardd.plist"].(map[string]any)
	if env, _ := wb["EnvironmentVariables"].(map[string]any); len(env) != 1 ||
		env["WB_ALLOW_METAL_COMPILATION"] != "1" || wb["RunAtLoad"] != true {
		t.Errorf("wakeboardd's job = %v", wb)
	}
	for _, p := range []string{"System/Library/xpc/.launchd.pruned", "System/Library/xpc/.launchd.own",
		"private/var/db/com.apple.xpc.launchd/disabled.plist"} {
		if _, err := os.Lstat(filepath.Join(root, p)); !os.IsNotExist(err) {
			t.Errorf("%s made: %v", p, err)
		}
	}
	if _, err := os.Lstat(set); !os.IsNotExist(err) {
		t.Errorf("dirs_cleaner not emptied: %v", err)
	}
	// A second run starts again from .orig and writes nothing new.
	st, _ := os.Stat(cache)
	if err := pruneVisionLaunchd(root); err != nil {
		t.Fatal(err)
	}
	if st2, _ := os.Stat(cache); !st2.ModTime().Equal(st.ModTime()) {
		t.Error("an unchanged job cache was written again")
	}
}

// A visionOS cache gets its own patches, not those of the caches without a list of their own,
// whose addresses are other firmwares'.
func TestVisionCacheGetsItsOwnCodePatches(t *testing.T) {
	dir := t.TempDir()
	hdr := make([]byte, 0x68)
	copy(hdr, "dyld_v1  arm64e")
	uuid, err := hex.DecodeString(visionCacheUUID)
	if err != nil || len(uuid) != 16 {
		t.Fatalf("bad UUID %q", visionCacheUUID)
	}
	copy(hdr[0x58:], uuid)
	if err := os.WriteFile(filepath.Join(dir, "dyld_shared_cache_arm64e"), hdr, 0o644); err != nil {
		t.Fatal(err)
	}
	defer selectCodePatches(t.TempDir()) // leave no selection behind for other tests
	selectCodePatches(dir)
	if len(activePatches) != len(visionCodePatches) || len(activePatches) == 0 ||
		activePatches[0].addr != visionCodePatches[0].addr {
		t.Fatalf("%d code patches selected for the visionOS cache, want its %d", len(activePatches), len(visionCodePatches))
	}
}

// The audio node's list of acoustic IDs becomes one value on a visionOS tree, and nothing
// changes on another device's tree or for a node that already has one value.
func TestVisionNarrowsAcousticID(t *testing.T) {
	list := append(append(append(append(u32(10001), u32(10003)...), u32(10004)...), u32(10005)...), u32(10006)...)
	mk := func(b []byte) *regNode {
		return &regNode{name: "device-tree", children: []*regNode{{name: "arm-io", children: []*regNode{
			{name: "audio", props: vDict{{"acoustic-id", vData(b)}}}}}}}
	}
	get := func(n *regNode) []byte {
		v, _ := n.children[0].children[0].props.get("acoustic-id")
		return v.(vData)
	}
	tree := mk(list)
	visionNarrowAcousticID(tree, "RealityDevice14,1")
	if got := get(tree); !bytes.Equal(got, u32(visionAcousticID)) {
		t.Fatalf("vision acoustic-id = %x, want %x", got, u32(visionAcousticID))
	}
	tree = mk(list)
	visionNarrowAcousticID(tree, "iPhone14,7")
	if got := get(tree); !bytes.Equal(got, list) {
		t.Fatalf("phone acoustic-id changed to %x", got)
	}
	tree = mk(u32(8008))
	visionNarrowAcousticID(tree, "RealityDevice14,1")
	if got := get(tree); !bytes.Equal(got, u32(8008)) {
		t.Fatalf("single acoustic-id changed to %x", got)
	}
}

func TestVisionSpeakerEQ(t *testing.T) {
	mk := func() *regNode {
		return &regNode{name: "device-tree", children: []*regNode{{name: "product", children: []*regNode{
			{name: "audio", props: vDict{{"acoustic-id", vData(u32(10001))}}}}}}}
	}
	tree := mk()
	visionSpeakerEQ(tree, "RealityDevice14,1")
	audio := tree.children[0].children[0]
	for _, k := range []string{"speaker-eq-0", "speaker-eq-1"} {
		v, _ := audio.props.get(k)
		b, ok := v.(vData)
		if !ok {
			t.Fatalf("%s missing", k)
		}
		// The header's record size and count, the records, and the checksum, as VirtualAudio
		// checks them.
		if v := binary.LittleEndian.Uint16(b); v < 1 || v > 5 {
			t.Fatalf("%s version %d", k, v)
		}
		end := 7 + int(b[2])*int(b[3])
		if len(b) != end+2 {
			t.Fatalf("%s is %d bytes, want %d", k, len(b), end+2)
		}
		sum := 0
		for _, x := range b[:end] {
			sum += int(x)
		}
		if got, want := int(binary.LittleEndian.Uint16(b[end:])), 0x10000-sum&0xffff; got != want {
			t.Fatalf("%s checksum %#x, want %#x", k, got, want)
		}
	}
	tree = mk()
	visionSpeakerEQ(tree, "iPhone14,7")
	if v, _ := tree.children[0].children[0].props.get("speaker-eq-0"); v != nil {
		t.Fatal("phone tree got speaker-eq-0")
	}
}
