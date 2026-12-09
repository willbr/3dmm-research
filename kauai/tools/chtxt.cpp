/* Copyright (c) Microsoft Corporation.
   Licensed under the MIT License. */

/***************************************************************************

    Chunky editor text document management

***************************************************************************/
#include "ched.h"
#include "handle_services.h"
ASSERTNAME

/***************************************************************************
    Constructor for a chunky text doc.
***************************************************************************/
CHTXD::CHTXD(PDocumentBase pdocb, ulong grfdoc) : CHTXD_PAR(pdocb, grfdoc)
{
}

/***************************************************************************
    Create a new chunky text doc.
***************************************************************************/
PCHTXD CHTXD::PchtxdNew(PFilename pfni, PFileByteStream pbsf, short osk, PDocumentBase pdocb, ulong grfdoc)
{
    AssertNilOrPo(pfni, ffniFile);
    AssertNilOrPo(pbsf, 0);
    AssertNilOrPo(pdocb, 0);
    PCHTXD pchtxd;

    if (pvNil == (pchtxd = NewObj CHTXD(pdocb, grfdoc)))
        return pvNil;

    if (!pchtxd->_FInit(pfni, pbsf, osk))
        ReleasePpo(&pchtxd);

    return pchtxd;
}

/***************************************************************************
    Create a new document display gob for the chunky text doc.
***************************************************************************/
PDocumentDisplayGraphicsObject CHTXD::PddgNew(PGraphicsObjectBlock pgcb)
{
    return CHTDD::PchtddNew(this, pgcb, vpappb->OnnDefFixed(), fontNil, vpappb->DypTextDef(), 4);
}

BEGIN_CMD_MAP(CHTDD, DocumentDisplayGraphicsObject)
ON_CID_GEN(cidCompileChunky, &CHTDD::FCmdCompileChunky, pvNil)
ON_CID_GEN(cidCompileScript, &CHTDD::FCmdCompileScript, pvNil)
ON_CID_GEN(cidAssembleScript, &CHTDD::FCmdCompileScript, pvNil)
END_CMD_MAP_NIL()

/***************************************************************************
    Constructor.
***************************************************************************/
CHTDD::CHTDD(PTextDocumentBase ptxtb, PGraphicsObjectBlock pgcb, long onn, ulong grfont, long dypFont, long cchTab)
    : CHTDD_PAR(ptxtb, pgcb, onn, grfont, dypFont, cchTab)
{
    _fMark = fFalse;
}

/***************************************************************************
    Create a new one.
***************************************************************************/
PCHTDD CHTDD::PchtddNew(PTextDocumentBase ptxtb, PGraphicsObjectBlock pgcb, long onn, ulong grfont, long dypFont, long cchTab)
{
    PCHTDD pchtdd;

    if (pvNil == (pchtdd = NewObj CHTDD(ptxtb, pgcb, onn, grfont, dypFont, cchTab)))
    {
        return pvNil;
    }

    if (!pchtdd->_FInit())
    {
        ReleasePpo(&pchtdd);
        return pvNil;
    }
    pchtdd->Activate(fTrue);

    AssertPo(pchtdd, 0);
    return pchtdd;
}

/***************************************************************************
    Compile this text file into a chunky file and open it.
***************************************************************************/
bool CHTDD::FCmdCompileChunky(PCommand pcmd)
{
    Filename fni;
    PChunkyFile pcfl;
    String stnFile;
    MessageSinkFile msfil;
    Chunky::Compiler chcm;
    PDOC pdoc;

    if (!fni.FGetTemp())
        return fTrue;

    Ptxtb()->GetName(&stnFile);
    pcfl = chcm.PcflCompile(Ptxtb()->Pbsf(), &stnFile, &fni, &msfil);
    if (pvNil == pcfl)
    {
        vpappb->TGiveAlertSz(PszLit("Compiling chunky file failed"), bkOk, cokExclamation);
        pcmd->cid = cidNil; // don't record

        // if the error file isn't empty, open it
        OpenSinkDoc(&msfil);
        return fTrue;
    }
    pdoc = DOC::PdocNew(&fni);
    pcfl->SetTemp(fTrue);
    ReleasePpo(&pcfl);
    if (pvNil == pdoc)
    {
        vpappb->TGiveAlertSz(PszLit("Can't open new chunky file"), bkOk, cokExclamation);
        pcmd->cid = cidNil; // don't record
        return fTrue;
    }
    pdoc->PdmdNew();
    ReleasePpo(&pdoc);
    return fTrue;
}

/***************************************************************************
    Compile this text file into a script and put it in a chunky file and
    open it.
***************************************************************************/
bool CHTDD::FCmdCompileScript(PCommand pcmd)
{
    AssertThis(0);
    AssertVarMem(pcmd);
    GraphicsObjectCompiler sccg;
    MessageSinkFile msfil;
    String stnFile;
    PScript pscpt;
    PDOC pdoc = pvNil;

    Ptxtb()->GetName(&stnFile);
    LexerBase lexb(Ptxtb()->Pbsf(), &stnFile);
    pscpt = sccg.PscptCompileLex(&lexb, pcmd->cid == cidCompileScript, &msfil);
    if (pvNil == pscpt)
    {
        vpappb->TGiveAlertSz(PszLit("Compiling script failed"), bkOk, cokExclamation);
        pcmd->cid = cidNil; // don't record

        // if the error file isn't empty, open it
        OpenSinkDoc(&msfil);
        return fTrue;
    }

    // add the chunk and write the data
    if (pvNil == (pdoc = DOC::PdocNew(pvNil)))
        goto LFail;

    if (!ScriptInterpreter::SaveScript(pscpt, pdoc->Pcfl(), kctgScript, 0))
    {
    LFail:
        vpappb->TGiveAlertSz(PszLit("Can't create new chunky file"), bkOk, cokExclamation);
        ScriptInterpreter::ReleaseScript(&pscpt);
        ReleasePpo(&pdoc);
        pcmd->cid = cidNil; // don't record
        return fTrue;
    }
    ScriptInterpreter::ReleaseScript(&pscpt);

    pdoc->PdmdNew();
    ReleasePpo(&pdoc);
    return fTrue;
}

/***************************************************************************
    Open the file based message sink file as a chunky text document.
***************************************************************************/
void OpenSinkDoc(PMessageSinkFile pmsfil)
{
    PDocumentBase pdocb;
    Filename fni;
    int temporary = 0;
    MMU32 bytes;

    const auto file = pmsfil->ReleaseFile();
    if (!file)
        return;
    const auto files = KauaiWorkingFileServices();
    if (!mm_block_file_size(files, file, &bytes) || !bytes)
    {
        files->release(files->context, file);
        return;
    }
    KauaiCopyBlockFilename(files, file, fni);
    mm_block_file_is_temp(files, file, &temporary);
    pdocb = (PDocumentBase)CHTXD::PchtxdNew(&fni);
    mm_block_file_set_temp(files, file, temporary);
    files->release(files->context, file);
    if (pvNil != pdocb)
    {
        pdocb->PdmdNew();
        ReleasePpo(&pdocb);
    }
}
