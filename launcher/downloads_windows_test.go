package main

import (
	"bytes"
	"os"
	"os/exec"
	"path/filepath"
	"strings"
	"testing"
)

// Gives FOLDER to Windows itself and to nobody else, as a folder of an account that is gone looks.
func closeFolder(t *testing.T, folder string) {
	t.Helper()
	icacls := func(args ...string) {
		if out, err := exec.Command("icacls", append([]string{folder}, args...)...).CombinedOutput(); err != nil {
			t.Fatalf("icacls %v: %v\n%s", args, err, out)
		}
	}
	icacls("/inheritance:r", "/grant:r", "*S-1-5-18:(OI)(CI)F")
	if _, err := os.ReadDir(folder); !os.IsPermission(err) {
		t.Skipf("This disk or account opens every folder: %v", err)
	}
	// The owner may always give the permissions back.
	t.Cleanup(func() {
		filepath.WalkDir(filepath.Dir(filepath.Dir(folder)), func(path string, entry os.DirEntry, err error) error {
			if err != nil {
				exec.Command("icacls", path, "/reset", "/T", "/C", "/Q").Run()
			}
			return nil
		})
	})
}

func TestDownloadsOfAnotherAccountAreSetAside(t *testing.T) {
	previous := windowsAccount
	defer func() { windowsAccount = previous }()
	account := "first"
	windowsAccount = func() (string, error) { return account, nil }

	data := t.TempDir()
	files := filepath.Join(data, "storage", "files")
	write := func(name string) {
		t.Helper()
		name = filepath.Join(files, name)
		if err := os.MkdirAll(filepath.Dir(name), 0755); err != nil {
			t.Fatal(err)
		}
		if err := os.WriteFile(name, []byte(name), 0644); err != nil {
			t.Fatal(err)
		}
	}
	exists := func(name string) bool { _, err := os.Lstat(filepath.Join(data, "storage", name)); return err == nil }
	check := func() string {
		t.Helper()
		var log bytes.Buffer
		if err := reopenDownloads(data, &log); err != nil {
			t.Fatal(err)
		}
		return log.String()
	}
	check() // a new installation has no storage yet
	write("il2cpp/Metadata/global-metadata.dat")
	write("octo/v1/301/0/name/file")
	write("octo/pdb/list")
	write("adrata/ud/file")

	account = "second"
	if said := check(); said != "" || !exists("files/octo/v1/301/0/name/file") || exists("files-closed-1") {
		t.Fatalf("Open folders were touched: %q", said)
	}

	// A closed folder anywhere takes the whole group of downloads with it. The account that checked last does not look again.
	closeFolder(t, filepath.Join(files, "octo", "v1", "301"))
	if said := check(); said != "" || exists("files-closed-1") {
		t.Fatalf("The same account looked again: %q", said)
	}
	account = "third"
	if said := check(); !strings.Contains(said, "files-closed-1") {
		t.Fatalf("Nothing was said: %q", said)
	}
	if exists("files/octo") || !exists("files-closed-1/octo/pdb/list") {
		t.Fatal("The closed downloads are still in the game's way")
	}
	if !exists("files/il2cpp/Metadata/global-metadata.dat") || !exists("files/adrata/ud/file") || exists("files-closed-1/il2cpp") {
		t.Fatal("An open folder did not come back")
	}

	// What an account cannot delete stays, and the next closed folder gets another name.
	write("octo/pdb/list")
	closeFolder(t, filepath.Join(files, "octo"))
	account = "fourth"
	if said := check(); !strings.Contains(said, "files-closed-2") || exists("files/octo") || !exists("files-closed-1/octo/v1/301") {
		t.Fatalf("The second closed folder: %q", said)
	}
	for _, folder := range []string{"files-closed-1/octo/v1/301", "files-closed-2/octo"} {
		if out, err := exec.Command("icacls", filepath.Join(data, "storage", folder), "/reset", "/T", "/Q").CombinedOutput(); err != nil {
			t.Fatalf("%v\n%s", err, out)
		}
	}
	// The first account is back and may delete its own.
	account = "first"
	if said := check(); said != "" || exists("files-closed-1") || exists("files-closed-2") || !exists("files/il2cpp/Metadata/global-metadata.dat") {
		t.Fatalf("Old downloads stayed: %q", said)
	}
}

func TestWindowsAccountIsASecurityIdentifier(t *testing.T) {
	account, err := windowsAccount()
	if err != nil || !strings.HasPrefix(account, "S-1-") {
		t.Fatalf("%q %v", account, err)
	}
}
