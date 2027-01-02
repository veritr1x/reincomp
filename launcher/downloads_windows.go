package main

import "syscall"

func init() {
	windowsAccount = func() (string, error) {
		token, err := syscall.OpenCurrentProcessToken()
		if err != nil {
			return "", err
		}
		defer token.Close()
		user, err := token.GetTokenUser()
		if err != nil {
			return "", err
		}
		return user.User.Sid.String()
	}
}
