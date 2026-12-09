/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************
    Author: ShonK
    Project: Kauai
    Reviewed:
    Copyright (c) Microsoft Corporation

    Script compiler declarations.

***************************************************************************/
#ifndef SCRCOM_H
#define SCRCOM_H
#include "mm/script_compile.h"
#include "mm/script_opcodes.h"

namespace ScriptCompiler {

using namespace ScriptInterpreter;
using namespace Group;

// script version numbers
// if you bump these, also bump the numbers in scrcomg.h
const short kswCurSccb = 0xA;  // this version
const short kswBackSccb = 0xA; // we can be read back to this version
const short kswMinSccb = 0xA;  // we can read back to this version

/***************************************************************************
    Run-time variable name.  The first 8 characters of the name are
    significant.  These 8 characters are packed into lu2 and the low
    2 bytes of lu1, so clients can store the info in 6 bytes. The high
    2 bytes of lu1 are used for array subscripts.
***************************************************************************/
struct RuntimeVariableName
{
    LegacyUlong lu1;
    LegacyUlong lu2;

    void SetFromStn(PString pstn);
    void GetStn(PString pstn);
};

/***************************************************************************
    The script compiler base class.
***************************************************************************/
typedef class CompilerBase *PCompilerBase;
#define CompilerBase_PAR BASE
#define kclsCompilerBase 'SCCB'
class CompilerBase : public CompilerBase_PAR
{
    RTCLASS_DEC

  protected:
    virtual short _SwCur(void);
    virtual short _SwBack(void);
    virtual short _SwMin(void);
    virtual int _Dialect(void);

  public:
    virtual PScript PscptCompileLex(PLexerBase plexb, bool fInFix, PMSNK pmsnk, LegacyLong ttEnd = ttNil);
    virtual PScript PscptCompileFil(PFileObject pfil, bool fInFix, PMSNK pmsnk);
    virtual PScript PscptCompileFni(Filename *pfni, bool fInFix, PMSNK pmsnk);
    virtual bool FDisassemble(PScript pscpt, PMSNK pmsnk, PMSNK pmsnkError = pvNil);
};

} // end of namespace ScriptCompiler

#endif //! SCRCOM_H
