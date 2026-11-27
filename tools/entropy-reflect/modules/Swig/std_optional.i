/* std_optional.i: std::optional<T> as a nullable / None value, in the style of SWIG's std_*.i files.
 *
 *   %optional_value(TYPE, CTYPE, CSTYPE, NAME, TO_C, FROM_C [, VALATTR])  a value carried as CTYPE
 *   %optional_scalar(TYPE, CSTYPE, NAME, VALUE [, VALATTR])              scalar with a builtin conversion type
 *   %optional_string()                                                   std::string
 *   %optional_proxy(TYPE, NAME)                                          a wrapped class (copied in and out)
 *
 * C#     CSTYPE? / string / proxy (null = empty)
 * Python value / str / proxy (None = empty)
 * C      value: pointer to struct NAME { unsigned char has; CTYPE value; } (NULL = empty), string: const char*
 *        (NULL = empty), class: object pointer (NULL = empty).
 * Results: C# is copied into a per-thread slot during the call and converted before return; C is caller-owned (free, the
 * class's delete function, or VolarySpanView_delete); Python converts inside the call.
 * TO_C and FROM_C convert one value; leave both empty when TYPE and CTYPE are the same.
 * Each form covers by value, const T& and T* (the last is what a data member getter and setter use).
 * %optional_proxy copies guard against a throwing copy with SWIG_CATCH_STDEXCEPT, so exception.i must be included first.
 */

%{
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
%}

#if defined(SWIGPYTHON)
%define %volary_py_value_in(PAT, TYPE, CTYPE, FROM_C, ASSIGN)
%typemap(in, fragment=SWIG_AsVal_frag(CTYPE)) PAT (std::optional<TYPE> tmp) {
  if ($input != Py_None) {
    CTYPE value;
    int ecode = SWIG_AsVal(CTYPE)($input, &value);

    if (!SWIG_IsOK(ecode)) {
      %argument_fail(ecode, "std::optional<TYPE>", $symname, $argnum);
    }

    tmp = FROM_C(value);
  }

  ASSIGN
}
%enddef

%define %volary_py_string_in(PAT, ASSIGN)
%typemap(in, fragment=SWIG_AsPtr_frag(std::string)) PAT (std::optional<std::string> tmp) {
  if ($input != Py_None) {
    std::string* value = 0;
    int ecode = SWIG_AsPtr(std::string)($input, &value);

    if (!SWIG_IsOK(ecode) || !value) {
      %argument_fail(ecode, "std::optional<std::string>", $symname, $argnum);
    }

    tmp = *value;

    if (SWIG_IsNewObj(ecode)) {
      delete value;
    }
  }

  ASSIGN
}
%enddef

%define %volary_py_proxy_in(PAT, TYPE, ASSIGN)
%typemap(in) PAT (std::optional<TYPE> tmp) {
  if ($input != Py_None) {
    void* argp = 0;
    int res = SWIG_ConvertPtr($input, &argp, $descriptor(TYPE*), 0);

    if (!SWIG_IsOK(res) || !argp) {
      %argument_fail(res, "std::optional<TYPE>", $symname, $argnum);
    }

    try {
      tmp = *%reinterpret_cast(argp, TYPE*);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }

  ASSIGN
}
%enddef
#endif

/* ---------------- value ---------------- */

%define %optional_value(TYPE, CTYPE, CSTYPE, NAME, TO_C, FROM_C, VALATTR...)

#if defined(SWIGC) && !defined(VOLARY_C_HEADER_IMPORTED)
%insert("cheader") %{
typedef struct NAME {
  unsigned char has;
  CTYPE value;
} NAME;
%}
#endif
%{
struct NAME {
  unsigned char has;
  CTYPE value;
};
%}

#if defined(SWIGCSHARP)
%{
static NAME* SWIGUNUSED NAME##_slot(const std::optional<TYPE>& source) {
  static thread_local NAME slot;
  slot.has = 0;
  slot.value = {};

  if (source.has_value()) {
    slot.has = 1;
    slot.value = TO_C(*source);
  }

  return &slot;
}
%}
#endif

#if defined(SWIGC)
%{
static NAME* SWIGUNUSED NAME##_copy(const std::optional<TYPE>& source) {
  NAME* copy = static_cast<NAME*>(malloc(sizeof(NAME)));

  if (copy) {
    copy->has = 0;
    copy->value = {};

    if (source.has_value()) {
      copy->has = 1;
      copy->value = TO_C(*source);
    }
  }

  return copy;
}
%}
#endif

#if defined(SWIGCSHARP) || defined(SWIGC)
%{
static std::optional<TYPE> SWIGUNUSED NAME##_value(const NAME* source) {
  std::optional<TYPE> value;

  if (source && source->has) {
    value = FROM_C(source->value);
  }

  return value;
}
%}
#endif

#if defined(SWIGCSHARP)

%pragma(csharp) imclasscode=%{
  [global::System.Runtime.InteropServices.StructLayout(global::System.Runtime.InteropServices.LayoutKind.Sequential)]
  public struct NAME {
    public byte has;
    VALATTR
    public CSTYPE value;

    internal static NAME Of(CSTYPE? source) {
      NAME slot = new NAME();

      if (source.HasValue) {
        slot.has = 1;
        slot.value = source.Value;
      }

      return slot;
    }

    internal static CSTYPE? From(global::System.IntPtr source) {
      NAME slot = global::System.Runtime.InteropServices.Marshal.PtrToStructure<NAME>(source);
      CSTYPE? result = null;

      if (slot.has != 0) {
        result = slot.value;
      }

      return result;
    }
  }
%}

// The struct travels by pointer both ways: SWIG's "= 0" return local rules out a by-value struct return.
%typemap(ctype) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* %{ NAME * %}
%typemap(imtype, out="global::System.IntPtr") std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* %{ ref $imclassname.NAME %}
%typemap(cstype) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* %{ CSTYPE? %}
%typemap(in) std::optional<TYPE> %{
  $1 = NAME##_value($input);
%}
%typemap(in) const std::optional<TYPE>& (std::optional<TYPE> tmp), std::optional<TYPE>* (std::optional<TYPE> tmp) %{
  tmp = NAME##_value($input);
  $1 = &tmp;
%}
%typemap(out) std::optional<TYPE> %{
  $result = NAME##_slot($1);
%}
%typemap(out) const std::optional<TYPE>&, std::optional<TYPE>* %{
  $result = NAME##_slot(*$1);
%}
%typemap(csin, pre="    $imclassname.NAME swig_opt_$csinput = $imclassname.NAME.Of($csinput);")
  std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* "ref swig_opt_$csinput"
%typemap(csout, excode=SWIGEXCODE) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* {
    global::System.IntPtr cPtr = $imcall;$excode
    return $imclassname.NAME.From(cPtr);
  }
%typemap(csvarin, excode=SWIGEXCODE2) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* %{
    set {
      $imclassname.NAME swig_opt_value = $imclassname.NAME.Of(value);
      $imcall;$excode
    } %}
%typemap(csvarout, excode=SWIGEXCODE2) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* %{
    get {
      global::System.IntPtr cPtr = $imcall;$excode
      return $imclassname.NAME.From(cPtr);
    } %}

#elif defined(SWIGPYTHON)

%volary_py_value_in(std::optional<TYPE>, TYPE, CTYPE, FROM_C, $1 = tmp;)
%volary_py_value_in(const std::optional<TYPE>&, TYPE, CTYPE, FROM_C, $1 = &tmp;)
%volary_py_value_in(std::optional<TYPE>*, TYPE, CTYPE, FROM_C, $1 = &tmp;)
%typemap(out, fragment=SWIG_From_frag(CTYPE)) std::optional<TYPE> {
  const std::optional<TYPE>& source = $1;
  $result = SWIG_Py_Void();

  if (source.has_value()) {
    $result = SWIG_From(CTYPE)(TO_C(*source));
  }
}
%typemap(out, fragment=SWIG_From_frag(CTYPE)) const std::optional<TYPE>&, std::optional<TYPE>* {
  $result = SWIG_Py_Void();

  if ($1->has_value()) {
    $result = SWIG_From(CTYPE)(TO_C(**$1));
  }
}
%typemap(typecheck, precedence=SWIG_TYPECHECK_POINTER, fragment=SWIG_AsVal_frag(CTYPE)) std::optional<TYPE>, const std::optional<TYPE>& {
  $1 = ($input == Py_None) || SWIG_IsOK(SWIG_AsVal(CTYPE)($input, (CTYPE*)0));
}

#elif defined(SWIGC)

// A NULL argument is an empty optional; a result is a new struct the caller releases with free.
%typemap(ctype) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* %{ NAME * %}
%typemap(in) std::optional<TYPE> %{
  $1 = NAME##_value($input);
%}
%typemap(in) const std::optional<TYPE>& (std::optional<TYPE> tmp), std::optional<TYPE>* (std::optional<TYPE> tmp) %{
  tmp = NAME##_value($input);
  $1 = &tmp;
%}
%typemap(out) std::optional<TYPE> %{
  $result = NAME##_copy($1);

  if (!$result) {
    SWIG_exception(SWIG_MemoryError, "out of memory");
  }
%}
%typemap(out) const std::optional<TYPE>&, std::optional<TYPE>* %{
  $result = NAME##_copy(*$1);

  if (!$result) {
    SWIG_exception(SWIG_MemoryError, "out of memory");
  }
%}

#endif
%enddef

%define %optional_scalar(TYPE, CSTYPE, NAME, VALUE, VALATTR...)
%optional_value(TYPE, VALUE, CSTYPE, NAME, , , VALATTR)
%enddef

/* ---------------- string ---------------- */

%define %optional_string()

#if defined(SWIGCSHARP)

%typemap(ctype) std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* "char *"
%typemap(imtype) std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* "string"
%typemap(cstype) std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* "string"
%typemap(in) std::optional<std::string> %{
  $1 = std::optional<std::string>();

  if ($input) {
    $1 = std::string($input);
  }
%}
%typemap(in) const std::optional<std::string>& (std::optional<std::string> tmp), std::optional<std::string>* (std::optional<std::string> tmp) %{
  if ($input) {
    tmp = std::string($input);
  }

  $1 = &tmp;
%}
%typemap(out) std::optional<std::string> %{
  const std::optional<std::string>& source = $1;
  $result = 0;

  if (source.has_value()) {
    $result = SWIG_csharp_string_callback(source->c_str());
  }
%}
%typemap(out) const std::optional<std::string>&, std::optional<std::string>* %{
  $result = 0;

  if ($1->has_value()) {
    $result = SWIG_csharp_string_callback((*$1)->c_str());
  }
%}
%typemap(csin) std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* "$csinput"
%typemap(csout, excode=SWIGEXCODE) std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* {
    string ret = $imcall;$excode
    return ret;
  }
%typemap(csvarout, excode=SWIGEXCODE2) std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* %{
    get {
      string ret = $imcall;$excode
      return ret;
    } %}

#elif defined(SWIGPYTHON)

%volary_py_string_in(std::optional<std::string>, $1 = tmp;)
%volary_py_string_in(const std::optional<std::string>&, $1 = &tmp;)
%volary_py_string_in(std::optional<std::string>*, $1 = &tmp;)
%typemap(typecheck, precedence=SWIG_TYPECHECK_STRING, fragment=SWIG_AsPtr_frag(std::string))
  std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* {
  $1 = ($input == Py_None) || SWIG_IsOK(SWIG_AsPtr(std::string)($input, nullptr));
}
%typemap(out, fragment=SWIG_From_frag(std::string)) std::optional<std::string> {
  const std::optional<std::string>& source = $1;
  $result = SWIG_Py_Void();

  if (source.has_value()) {
    $result = SWIG_From(std::string)(*source);
  }
}
%typemap(out, fragment=SWIG_From_frag(std::string)) const std::optional<std::string>&, std::optional<std::string>* {
  $result = SWIG_Py_Void();

  if ($1->has_value()) {
    $result = SWIG_From(std::string)(**$1);
  }
}

#elif defined(SWIGC)

%typemap(ctype) std::optional<std::string>, const std::optional<std::string>&, std::optional<std::string>* "const char *"
%typemap(in) std::optional<std::string> %{
  $1 = std::optional<std::string>();

  if ($input) {
    $1 = std::string($input);
  }
%}
%typemap(in) const std::optional<std::string>& (std::optional<std::string> tmp), std::optional<std::string>* (std::optional<std::string> tmp) %{
  if ($input) {
    tmp = std::string($input);
  }

  $1 = &tmp;
%}
// The returned text is a new copy the caller releases with free.
%typemap(out) std::optional<std::string> %{
  const std::optional<std::string>& source = $1;
  $result = 0;

  if (source.has_value()) {
    $result = strdup(source->c_str());

    if (!$result) {
      SWIG_exception(SWIG_MemoryError, "out of memory");
    }
  }
%}
%typemap(out) const std::optional<std::string>&, std::optional<std::string>* %{
  $result = 0;

  if ($1->has_value()) {
    $result = strdup((*$1)->c_str());

    if (!$result) {
      SWIG_exception(SWIG_MemoryError, "out of memory");
    }
  }
%}

#endif
%enddef

/* ---------------- wrapped class ---------------- */

%define %optional_proxy(TYPE, NAME)

#if defined(SWIGCSHARP)

%typemap(ctype) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* "void *"
%typemap(imtype, out="global::System.IntPtr") std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* "global::System.Runtime.InteropServices.HandleRef"
%typemap(cstype) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* "$typemap(cstype, TYPE)"
// Every copy of TYPE runs outside %exception, so each is guarded here the way the by-value typemaps in Policy.i are.
%typemap(in, canthrow=1) std::optional<TYPE> %{
  $1 = std::optional<TYPE>();

  if ($input) {
    try {
      $1 = *(TYPE*)$input;
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
%}
%typemap(in, canthrow=1) const std::optional<TYPE>& (std::optional<TYPE> tmp), std::optional<TYPE>* (std::optional<TYPE> tmp) %{
  if ($input) {
    try {
      tmp = *(TYPE*)$input;
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }

  $1 = &tmp;
%}
%typemap(out, canthrow=1) std::optional<TYPE> %{
  const std::optional<TYPE>& source = $1;
  $result = 0;

  if (source.has_value()) {
    try {
      $result = new TYPE(*source);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
%}
%typemap(out, canthrow=1) const std::optional<TYPE>&, std::optional<TYPE>* %{
  $result = 0;

  if ($1->has_value()) {
    try {
      $result = new TYPE(**$1);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
%}
%typemap(csin) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* "$typemap(cstype, TYPE).getCPtr($csinput)"
%typemap(csout, excode=SWIGEXCODE) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* {
    global::System.IntPtr cPtr = $imcall;
    $typemap(cstype, TYPE) ret = null;

    if (cPtr != global::System.IntPtr.Zero) {
      ret = new $typemap(cstype, TYPE)(cPtr, true);
    }

    $excode
    return ret;
  }
%typemap(csvarout, excode=SWIGEXCODE2) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* %{
    get {
      global::System.IntPtr cPtr = $imcall;
      $typemap(cstype, TYPE) ret = null;

      if (cPtr != global::System.IntPtr.Zero) {
        ret = new $typemap(cstype, TYPE)(cPtr, true);
      }

      $excode
      return ret;
    } %}

#elif defined(SWIGPYTHON)

%volary_py_proxy_in(std::optional<TYPE>, TYPE, $1 = tmp;)
%volary_py_proxy_in(const std::optional<TYPE>&, TYPE, $1 = &tmp;)
%volary_py_proxy_in(std::optional<TYPE>*, TYPE, $1 = &tmp;)
%typemap(out) std::optional<TYPE> {
  const std::optional<TYPE>& source = $1;
  $result = SWIG_Py_Void();

  if (source.has_value()) {
    try {
      $result = SWIG_NewPointerObj(new TYPE(*source), $descriptor(TYPE*), SWIG_POINTER_OWN);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
}
%typemap(out) const std::optional<TYPE>&, std::optional<TYPE>* {
  $result = SWIG_Py_Void();

  if ($1->has_value()) {
    try {
      $result = SWIG_NewPointerObj(new TYPE(**$1), $descriptor(TYPE*), SWIG_POINTER_OWN);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
}

#elif defined(SWIGC)

%typemap(ctype) std::optional<TYPE>, const std::optional<TYPE>&, std::optional<TYPE>* "$typemap(ctype, TYPE*)"
%typemap(in) std::optional<TYPE> %{
  $1 = std::optional<TYPE>();

  if ($input) {
    try {
      $1 = *(TYPE*)$input;
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
%}
%typemap(in) const std::optional<TYPE>& (std::optional<TYPE> tmp), std::optional<TYPE>* (std::optional<TYPE> tmp) %{
  if ($input) {
    try {
      tmp = *(TYPE*)$input;
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }

  $1 = &tmp;
%}
%typemap(out) std::optional<TYPE> %{
  const std::optional<TYPE>& source = $1;
  $result = 0;

  if (source.has_value()) {
    try {
      $result = (SwigObj*)new TYPE(*source);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
%}
%typemap(out) const std::optional<TYPE>&, std::optional<TYPE>* %{
  $result = 0;

  if ($1->has_value()) {
    try {
      $result = (SwigObj*)new TYPE(**$1);
    }
    SWIG_CATCH_STDEXCEPT
    catch (...) {
      SWIG_exception(SWIG_UnknownError, "unknown native exception");
    }
  }
%}

#endif
%enddef
