package main

import (
	"errors"
	"fmt"
	"io"
	"io/fs"
	"os"
	"path/filepath"
)

// Until 1.18.0 the Windows player gave the folders of the game's downloads
// to the Windows account it ran in, and to no other. After Windows is
// installed again, or with the disk in another computer, the new account
// cannot open them and the game loads for ever. Nothing in them is the
// player's own: the game makes them again from the imported files.

// windowsAccount names the account the launcher runs in. It is nil where the player never made such folders.
var windowsAccount func() (string, error)

// The account that last checked the downloads, in the data folder.
const downloadsAccount = "downloads-account"

// reopenDownloads sets aside the folders in the game's storage that this
// account may not open. It looks once for each account.
func reopenDownloads(data string, log io.Writer) error {
	if windowsAccount == nil {
		return nil
	}
	account, err := windowsAccount()
	if err != nil {
		fmt.Fprintln(log, "Checking the game's downloads:", err)
		return nil
	}
	record := filepath.Join(data, downloadsAccount)
	if last, err := os.ReadFile(record); err == nil && string(last) == account {
		return nil
	}
	if err := setClosedDownloadsAside(filepath.Join(data, "storage"), log); err != nil {
		return err
	}
	if err := os.MkdirAll(data, 0755); err != nil {
		return err
	}
	return os.WriteFile(record, []byte(account), 0644)
}

func setClosedDownloadsAside(storage string, log io.Writer) error {
	files := filepath.Join(storage, "files")
	entries, err := os.ReadDir(files)
	if errors.Is(err, fs.ErrNotExist) {
		return nil
	}
	if err != nil {
		return fmt.Errorf("Windows could not open the game's files in %s: %w", files, err)
	}
	// What an earlier check set aside goes away as soon as an account that may delete it starts the game.
	earlier, _ := filepath.Glob(files + "-closed-*")
	for _, folder := range earlier {
		os.RemoveAll(folder)
	}
	closed := map[string]bool{}
	for _, entry := range entries {
		if entry.IsDir() && !opens(filepath.Join(files, entry.Name())) {
			closed[entry.Name()] = true
		}
	}
	if len(closed) == 0 {
		return nil
	}
	// Windows does not let this account move a closed folder, only the one that holds it. The rest comes back.
	aside := ""
	for number := 1; ; number++ {
		aside = fmt.Sprintf("%s-closed-%d", files, number)
		if _, err := os.Lstat(aside); errors.Is(err, fs.ErrNotExist) {
			break
		} else if err != nil {
			return err
		}
	}
	err = os.Rename(files, aside)
	if err == nil {
		err = os.Mkdir(files, 0755)
	}
	for _, entry := range entries {
		if err == nil && !closed[entry.Name()] {
			err = os.Rename(filepath.Join(aside, entry.Name()), filepath.Join(files, entry.Name()))
		}
	}
	if err != nil {
		return fmt.Errorf("The game's downloads in %s belong to another Windows account, and this one could not replace them. "+
			"Give your account full control of that folder in its Properties, under Security, then start again.\n\n%w", files, err)
	}
	fmt.Fprintf(log, "The game's downloads belonged to another Windows account. They are now in %s, which you can delete, and the game makes them again.\n", aside)
	return nil
}

// opens tells whether this account can list a folder and every folder in it.
func opens(folder string) bool {
	entries, err := os.ReadDir(folder)
	if err != nil {
		return !errors.Is(err, fs.ErrPermission)
	}
	for _, entry := range entries {
		if entry.IsDir() && !opens(filepath.Join(folder, entry.Name())) {
			return false
		}
	}
	return true
}
