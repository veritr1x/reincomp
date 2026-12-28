package main

import (
	"archive/zip"
	"bytes"
	"testing"
)

func TestApkShaderRange(t *testing.T) {
	var buf bytes.Buffer
	z := zip.NewWriter(&buf)
	for path, contents := range map[string]string{
		"assets/bin/Data/Resources/unity_builtin_extra": "builtin",
		"assets/bin/Data/Resources/other":               "ignored",
		"a.split0":                                      "abcd", "a.split1": "efgh", "a.split2": "ij",
		"b": "0123456", "b.split0": "must not join regular files",
	} {
		f, err := z.Create(path)
		if err != nil {
			t.Fatal(err)
		}
		if _, err = f.Write([]byte(contents)); err != nil {
			t.Fatal(err)
		}
	}
	if err := z.Close(); err != nil {
		t.Fatal(err)
	}
	reader, err := zip.NewReader(bytes.NewReader(buf.Bytes()), int64(buf.Len()))
	if err != nil {
		t.Fatal(err)
	}
	r := shaderFiles{apk: &zip.ReadCloser{Reader: *reader}}
	builtin := command{Bundle: "player/Resources/unity_builtin_extra", Offset: 1, Size: 4}
	if got := string(r.read("", builtin)); got != "uilt" {
		t.Errorf("builtin returned %q", got)
	}
	builtin.Bundle = "player/Resources/other"
	if r.read("", builtin) != nil {
		t.Error("unexpected resource read")
	}
	for _, tc := range []struct {
		path        string
		start, size int
		want        string
	}{
		{"a", 2, 7, "cdefghi"}, {"a", 8, 2, "ij"}, {"a", 0, 5, "abcde"},
		{"a", 8, 3, ""}, {"b", 4, 3, "456"}, {"b", 5, 3, ""}, {"missing", 0, 1, ""},
	} {
		if got := string(apkRange(reader, tc.path, tc.start, tc.size)); got != tc.want {
			t.Errorf("%+v returned %q", tc, got)
		}
	}
}
