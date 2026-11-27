/* std_span.i: std::span<T> and std::span<const T> of scalars, in the style of SWIG's std_*.i files.
 *
 *   %span_scalar(TYPE, CSTYPE, VALUE)   sequence out as a C# array / Python list
 *   %span_bytes(TYPE, CSTYPE)    one-byte TYPE (signed char, unsigned char, char, std::byte): C# byte[] or sbyte[] /
 *                                Python bytes. CSTYPE is byte or sbyte and also picks the Python element conversion.
 *
 * Argument (span<const T> and span<T>)
 *   C#      T[]; the array is pinned for the call, so a mutable span writes straight into it
 *   Python  the std::vector<T> proxy or, for one-byte T, a bytearray: zero copy, writable for span<T>;
 *           span<const T> also takes bytes (zero copy, one-byte T) or any sequence (copied).
 *   C       pointer to struct VolarySpanView { void* data; size_t size; } (NULL = empty), no copy
 * Results: C# is copied into a per-thread buffer during the call and converted before return (T[] for CSTYPE byte, sbyte,
 * short, ushort, int, uint, long, ulong, float, double); C is caller-owned (VolarySpanView_delete); Python converts inside the call.
 */

%{
#include <cstddef>
#include <cstring>
#include <span>
#include <vector>
%}

#if defined(SWIGC)
%insert("cheader") %{
#ifndef VOLARY_SPAN_VIEW_DEFINED
#define VOLARY_SPAN_VIEW_DEFINED
#include <stddef.h>
typedef struct VolarySpanView {
  void* data;
  size_t size;
} VolarySpanView;
#endif
%}
#endif
%{
struct VolarySpanView {
  void* data;
  size_t size;
};
%}

#if defined(SWIGC)
%typemap(ctype) VolarySpanView * "VolarySpanView *"
#ifndef VOLARY_SPAN_DELETE_IMPORTED
%inline %{
inline void VolarySpanView_delete(VolarySpanView* view) {
  delete view;
}
%}
#endif
#endif

#if defined(SWIGCSHARP)
%pragma(csharp) imclasscode=%{
  [global::System.Runtime.InteropServices.StructLayout(global::System.Runtime.InteropServices.LayoutKind.Sequential)]
  public struct SpanView {
    public global::System.IntPtr data;
    public ulong size;
  }

  // Marshal.Copy has no sbyte, ushort, uint or ulong overload; those copy through the same-size signed array.
  internal static void SpanCopy(global::System.IntPtr source, byte[] target) {
    global::System.Runtime.InteropServices.Marshal.Copy(source, target, 0, target.Length);
  }

  internal static void SpanCopy(global::System.IntPtr source, short[] target) {
    global::System.Runtime.InteropServices.Marshal.Copy(source, target, 0, target.Length);
  }

  internal static void SpanCopy(global::System.IntPtr source, int[] target) {
    global::System.Runtime.InteropServices.Marshal.Copy(source, target, 0, target.Length);
  }

  internal static void SpanCopy(global::System.IntPtr source, long[] target) {
    global::System.Runtime.InteropServices.Marshal.Copy(source, target, 0, target.Length);
  }

  internal static void SpanCopy(global::System.IntPtr source, float[] target) {
    global::System.Runtime.InteropServices.Marshal.Copy(source, target, 0, target.Length);
  }

  internal static void SpanCopy(global::System.IntPtr source, double[] target) {
    global::System.Runtime.InteropServices.Marshal.Copy(source, target, 0, target.Length);
  }

  internal static void SpanCopy(global::System.IntPtr source, sbyte[] target) {
    byte[] raw = new byte[target.Length];
    SpanCopy(source, raw);
    global::System.Buffer.BlockCopy(raw, 0, target, 0, raw.Length);
  }

  internal static void SpanCopy(global::System.IntPtr source, ushort[] target) {
    short[] raw = new short[target.Length];
    SpanCopy(source, raw);
    global::System.Buffer.BlockCopy(raw, 0, target, 0, raw.Length * 2);
  }

  internal static void SpanCopy(global::System.IntPtr source, uint[] target) {
    int[] raw = new int[target.Length];
    SpanCopy(source, raw);
    global::System.Buffer.BlockCopy(raw, 0, target, 0, raw.Length * 4);
  }

  internal static void SpanCopy(global::System.IntPtr source, ulong[] target) {
    long[] raw = new long[target.Length];
    SpanCopy(source, raw);
    global::System.Buffer.BlockCopy(raw, 0, target, 0, raw.Length * 8);
  }
%}
#endif

#if defined(SWIGPYTHON)
// VALUE is the type one sequence element converts through; TYPE is cast from it (std::byte has no SWIG conversion).
%define %volary_py_span_in(PAT, TYPE, SEQUENCE, VALUE)
%typemap(typecheck, precedence=SWIG_TYPECHECK_VECTOR) PAT {
  void* pointer = nullptr;
  $1 = (SWIG_IsOK(SWIG_ConvertPtr($input, &pointer, $descriptor(std::vector<TYPE>*), 0)) && pointer) ||
       (sizeof(TYPE) == 1 && PyByteArray_Check($input)) ||
       (SEQUENCE && PySequence_Check($input) && !PyUnicode_Check($input));
}
%typemap(in, fragment=SWIG_AsVal_frag(VALUE)) PAT (std::vector<TYPE> tmp) {
  void* argp = 0;
  char* bytes = 0;
  Py_ssize_t byteCount = 0;

  if (SWIG_IsOK(SWIG_ConvertPtr($input, &argp, $descriptor(std::vector<TYPE>*), 0)) && argp) {
    std::vector<TYPE>* vec = static_cast<std::vector<TYPE>*>(argp);
    $1 = $1_ltype(vec->data(), vec->size());
  } else if (sizeof(TYPE) == 1 && PyByteArray_Check($input)) {
    $1 = $1_ltype(reinterpret_cast<TYPE*>(PyByteArray_AsString($input)), static_cast<size_t>(PyByteArray_Size($input)));
  } else if (SEQUENCE && sizeof(TYPE) == 1 && PyBytes_Check($input) && PyBytes_AsStringAndSize($input, &bytes, &byteCount) == 0) {
    $1 = $1_ltype(reinterpret_cast<TYPE*>(bytes), static_cast<size_t>(byteCount));
  } else {
    PyErr_Clear();

    if (!SEQUENCE || !PySequence_Check($input) || PyUnicode_Check($input)) {
      PyErr_SetString(PyExc_TypeError, "expected a vector, bytearray or (for a const span) a sequence for std::span<TYPE>");
      SWIG_fail;
    }

    Py_ssize_t count = PySequence_Size($input);

    if (count < 0) {
      SWIG_fail;
    }

    try {
      tmp.reserve(static_cast<size_t>(count));
    } catch (const std::exception&) {
      PyErr_NoMemory();
      SWIG_fail;
    }

    for (Py_ssize_t index = 0; index < count; ++index) {
      PyObject* element = PySequence_GetItem($input, index);

      if (!element) {
        SWIG_fail;
      }

      VALUE value;
      int ecode = SWIG_AsVal(VALUE)(element, &value);
      Py_DECREF(element);

      if (!SWIG_IsOK(ecode)) {
        %argument_fail(ecode, "std::span<TYPE>", $symname, $argnum);
      }

      tmp.push_back(static_cast<TYPE>(value));
    }

    $1 = $1_ltype(tmp.data(), tmp.size());
  }
}
%enddef
#endif

%define %volary_span_common(TYPE, CSTYPE, VALUE)

#if defined(SWIGCSHARP)

// The view travels by pointer: in as "ref", out as a pointer to a per-thread slot over a per-thread copy of the bytes.
%typemap(ctype) std::span<TYPE>, std::span<const TYPE> "VolarySpanView *"
%typemap(imtype, out="global::System.IntPtr") std::span<TYPE>, std::span<const TYPE> "ref SpanView"
%typemap(cstype) std::span<TYPE>, std::span<const TYPE> "CSTYPE[]"
%typemap(in) std::span<TYPE>, std::span<const TYPE> %{
  $1 = $1_ltype(static_cast<TYPE*>($input->data), static_cast<size_t>($input->size));
%}
%typemap(out) std::span<TYPE>, std::span<const TYPE> %{
  static thread_local std::vector<unsigned char> $1_bytes;
  static thread_local VolarySpanView $1_slot;
  $1_bytes.resize($1.size() * sizeof(TYPE));

  if (!$1_bytes.empty()) {
    std::memcpy($1_bytes.data(), $1.data(), $1_bytes.size());
  }

  $1_slot.data = $1_bytes.data();
  $1_slot.size = $1.size();
  $result = &$1_slot;
%}
%typemap(csin, pre="    var swig_pin_$csinput = global::System.Runtime.InteropServices.GCHandle.Alloc($csinput, global::System.Runtime.InteropServices.GCHandleType.Pinned);\n    try {\n    $imclassname.SpanView swig_view_$csinput = new $imclassname.SpanView { data = swig_pin_$csinput.AddrOfPinnedObject(), size = (ulong)$csinput.Length };",
  terminator="    } finally {\n      swig_pin_$csinput.Free();\n    }") std::span<TYPE>, std::span<const TYPE>
  "ref swig_view_$csinput"
%typemap(csout, excode=SWIGEXCODE) std::span<TYPE>, std::span<const TYPE> {
    global::System.IntPtr cPtr = $imcall;$excode
    $imclassname.SpanView ret = global::System.Runtime.InteropServices.Marshal.PtrToStructure<$imclassname.SpanView>(cPtr);
    CSTYPE[] array = new CSTYPE[(int)ret.size];

    if (array.Length > 0) {
      $imclassname.SpanCopy(ret.data, array);
    }

    return array;
  }

#elif defined(SWIGPYTHON)

%volary_py_span_in(std::span<const TYPE>, TYPE, 1, VALUE)
%volary_py_span_in(std::span<TYPE>, TYPE, 0, VALUE)

#elif defined(SWIGC)

// NULL is an empty span; a result is a new view the caller releases with VolarySpanView_delete.
%typemap(ctype) std::span<TYPE>, std::span<const TYPE> "VolarySpanView *"
%typemap(in) std::span<TYPE>, std::span<const TYPE> %{
  if ($input) {
    $1 = $1_ltype(static_cast<TYPE*>($input->data), static_cast<size_t>($input->size));
  }
%}
%typemap(out) std::span<TYPE>, std::span<const TYPE> %{
  $result = 0;

  try {
    $result = new VolarySpanView{const_cast<void*>(static_cast<const void*>($1.data())), $1.size()};
  }
  SWIG_CATCH_STDEXCEPT
  catch (...) {
    SWIG_exception(SWIG_UnknownError, "unknown native exception");
  }
%}

#endif
%enddef

%define %span_scalar(TYPE, CSTYPE, VALUE)
%volary_span_common(TYPE, CSTYPE, VALUE)
#if defined(SWIGPYTHON)
%typemap(out, fragment=SWIG_From_frag(VALUE)) std::span<TYPE>, std::span<const TYPE> {
  $result = PyList_New(static_cast<Py_ssize_t>($1.size()));

  for (size_t index = 0; index < $1.size(); ++index) {
    PyList_SetItem($result, static_cast<Py_ssize_t>(index), SWIG_From(VALUE)($1[index]));
  }
}
#endif
%enddef

%define %span_bytes(TYPE, CSTYPE)
#if #CSTYPE == "sbyte"
%volary_span_common(TYPE, CSTYPE, signed char)
#else
%volary_span_common(TYPE, CSTYPE, unsigned char)
#endif
#if defined(SWIGPYTHON)
%typemap(out) std::span<TYPE>, std::span<const TYPE> {
  $result = PyBytes_FromStringAndSize(reinterpret_cast<const char*>($1.data()), static_cast<Py_ssize_t>($1.size()));
}
#endif
%enddef
