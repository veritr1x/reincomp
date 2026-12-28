/* Static native bindings for Bunker's Python app. Python objects never cross
 * into another interpreter or a Unity thread. */
#define PY_SSIZE_T_CLEAN
#include <Python.h>
#include <openssl/evp.h>
#include <limits.h>

#define CIPHER "nxpods.EVP_CIPHER_CTX"
static void cipher_free(PyObject *capsule) {
  EVP_CIPHER_CTX_free(PyCapsule_GetPointer(capsule, CIPHER));
}

static PyObject *cipher_open(PyObject *self, PyObject *args) {
  const unsigned char *key, *iv;
  Py_ssize_t n, v;
  int encrypt;
  if (!PyArg_ParseTuple(args, "y#y#p", &key, &n, &iv, &v, &encrypt)) return NULL;
  const EVP_CIPHER *type = n == 32 ? EVP_aes_256_cbc() :
                           n == 24 ? EVP_aes_192_cbc() :
                           n == 16 ? EVP_aes_128_cbc() : NULL;
  if (!type || v != EVP_CIPHER_iv_length(type)) return PyErr_Format(PyExc_ValueError, "Invalid cipher parameters");
  EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
  if (!ctx) return PyErr_NoMemory();
  if (!EVP_CipherInit_ex(ctx, type, NULL, key, iv, encrypt) || !EVP_CIPHER_CTX_set_padding(ctx, 0)) {
    EVP_CIPHER_CTX_free(ctx);
    return PyErr_Format(PyExc_RuntimeError, "Cannot initialize provider");
  }
  PyObject *capsule = PyCapsule_New(ctx, CIPHER, cipher_free);
  if (!capsule) EVP_CIPHER_CTX_free(ctx);
  return capsule;
}

static PyObject *cipher_update(PyObject *self, PyObject *args) {
  const unsigned char *src;
  Py_ssize_t size;
  PyObject *capsule;
  if (!PyArg_ParseTuple(args, "Oy#", &capsule, &src, &size)) return NULL;
  EVP_CIPHER_CTX *ctx = PyCapsule_GetPointer(capsule, CIPHER);
  if (!ctx) return NULL;
  if (size > INT_MAX - EVP_MAX_BLOCK_LENGTH || size % EVP_CIPHER_CTX_block_size(ctx))
    return PyErr_Format(PyExc_ValueError, "Invalid block length");
  PyObject *result = PyBytes_FromStringAndSize(NULL, size + EVP_MAX_BLOCK_LENGTH);
  if (!result) return NULL;
  int written = 0;
  if (!EVP_CipherUpdate(ctx, (unsigned char *)PyBytes_AS_STRING(result), &written, src, (int)size) ||
      written != size) {
    Py_DECREF(result);
    return PyErr_Format(PyExc_ValueError, "Provider operation failed");
  }
  if (_PyBytes_Resize(&result, written)) return NULL;
  return result;
}

#include "nx_pods.h"
#include "nxgo.h"
#include "nx_package.h"
#include "rd_game.h"
#include "config.h"

static PyObject *call(PyObject *self, PyObject *request) {
  char *input;
  Py_ssize_t length;
  if (PyBytes_AsStringAndSize(request, &input, &length) < 0) return NULL;
  void *data = NULL;
  size_t size = 0;
  int ok;
  Py_BEGIN_ALLOW_THREADS
  ok = nx_pods_request(input, (size_t)length, &data, &size);
  Py_END_ALLOW_THREADS
  if (ok <= 0 || !data || !size) {
    free(data);
    return PyErr_Format(PyExc_RuntimeError, "Bunker's server is unavailable");
  }
  char *out = data;
  PyObject *value = PyUnicode_DecodeUTF8(out + 1, size - 1, "strict");
  if (value && out[0]) {
    PyErr_SetObject(PyExc_RuntimeError, value);
    Py_CLEAR(value);
  }
  free(data);
  return value;
}

static PyObject *ready(PyObject *self, PyObject *args) {
  unsigned port, archive;
  if (!PyArg_ParseTuple(args, "II", &port, &archive)) return NULL;
  nx_pods_ready(port, archive);
  Py_RETURN_NONE;
}

static PyObject *phase(PyObject *self, PyObject *arg) {
  long step = PyLong_AsLong(arg);
  if (step < 0 || step > 2) return PyErr_Format(PyExc_ValueError, "Invalid loading phase");
  nx_pods_preparing((int)step);
  Py_RETURN_NONE;
}

static PyObject *admit(PyObject *self, PyObject *arg) {
  const char *ticket = PyUnicode_AsUTF8(arg);
  if (!ticket) return NULL;
  return PyBool_FromLong(nx_pods_admit(ticket));
}

static PyObject *quit_game(PyObject *self, PyObject *args) {
  nx_pods_quit_game();
  Py_RETURN_NONE;
}

static PyObject *stopping(PyObject *self, PyObject *args) { return PyBool_FromLong(nx_pods_stopping()); }
static PyObject *server_status(PyObject *self, PyObject *args) { return PyLong_FromLong(nxgo_status()); }
static PyObject *revision(PyObject *self, PyObject *args) { return PyLong_FromUnsignedLong(nx_pods_revision()); }
static PyObject *high_fps(PyObject *self, PyObject *args) { return PyBool_FromLong(config.high_frame_rate); }
static PyObject *paths(PyObject *self, PyObject *args) {
#ifdef NIER_EMU
  int emu = 1;
#else
  int emu = 0;
#endif
  const char *assets = nx_package_assets();
  if (!strncmp(assets, "sdmc:", 5)) assets += 5;
  return Py_BuildValue("(ssi)", RD_GAME_HOME_DIR, assets, emu);
}

static PyMethodDef methods[] = {
  {"call", call, METH_O, NULL},
  {"ready", ready, METH_VARARGS, NULL},
  {"phase", phase, METH_O, NULL},
  {"admit", admit, METH_O, NULL},
  {"revision", revision, METH_NOARGS, NULL},
  {"quit_game", quit_game, METH_NOARGS, NULL},
  {"stopping", stopping, METH_NOARGS, NULL},
  {"server_status", server_status, METH_NOARGS, NULL},
  {"high_fps", high_fps, METH_NOARGS, NULL},
  {"paths", paths, METH_NOARGS, NULL},
  {"cipher_open", cipher_open, METH_VARARGS, NULL},
  {"cipher_update", cipher_update, METH_VARARGS, NULL},
  {NULL, NULL, 0, NULL},
};

static struct PyModuleDef module = { PyModuleDef_HEAD_INIT, "_nxpods", NULL, -1, methods };
PyMODINIT_FUNC PyInit__nxpods(void) { return PyModule_Create(&module); }
