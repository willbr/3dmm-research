#ifndef ENGINE_MOVIE_SOUND_FIXTURE_H
#define ENGINE_MOVIE_SOUND_FIXTURE_H
#include "movie_state_fixture.h"
#include "engine_sound_writer.h"
#ifdef MM_TEST_NATIVE_AUDIOMAN
#include "audioman.h"
#include "sndampri.h"

static bool TestClassicWaveCache(std::vector<byte> &wave)
{
    auto file = ChunkyFile::PcflCreateTemp();
    auto cache = file ? ChunkyResourceFile::PcrfNew(file, 1024 * 1024) : nullptr;
    byte invalid[32] = {};
    ChunkNumber packed, broken;
    bool ok = cache && file->FAddPv(wave.data(), static_cast<LegacyLong>((wave.size)()), kctgWave, &packed) &&
              file->FPackData(kctgWave, packed) && file->FPacked(kctgWave, packed) &&
              file->FAddPv(invalid, sizeof(invalid), kctgWave, &broken);
    if (ok)
    {
        auto sound = static_cast<PCachedAudioManSound>(cache->PbacoFetch(kctgWave, packed, CachedAudioManSound::FReadCams));
        auto bad = cache->PbacoFetch(kctgWave, broken, CachedAudioManSound::FReadCams);
        ok = sound && sound->psnd && sound->psnd->GetSamples() == 4096 && !bad;
        ReleasePpo(&bad);
        ReleasePpo(&sound);
    }
    ReleasePpo(&cache);
    ReleasePpo(&file);
    if (!ok)
        std::fputs("Classic AudioMan cache fixture failed.\n", stderr);
    return ok;
}
#endif
class MovieSoundFixtureAccess : public Movie
{
  public:
    static MMMovieState *Data(PMovie movie)
    {
        auto member = &MovieSoundFixtureAccess::_document;
        return &(movie->*member).movie;
    }
};
static bool CopyFixtureSound(PMovie movie, MMResourceCache *source, MMU32 number, MMU32 *output)
{
    struct Copy
    {
        MMResourceCache *source;
        MMU32 number, *output;
    } request{source, number, output};
    return movie->WithSoundSave([](void *p, const MMMovieSoundServices *services) {
        const auto &copy = *static_cast<const Copy *>(p);
        return mm_movie_sound_copy(copy.source, copy.number, copy.output, services);
    }, &request) != 0;
}
static bool ImportFixtureSound(PMovie movie, PFileObject file, MMI32 style, MMU32 *output,
                               const MMStringValue *title)
{
    const auto input = EngineSoundFileImport(file, title, MM_SOUND_FILE_AUTO);
    MMMovieSoundImportRequest request{&input, style, output, nullptr};
    return movie->WithSoundSave(mm_movie_sound_import_scoped, &request) > 0;
}

static bool TestPrivateSoundRoundTrip(PMovie parent, PFileObject input, long style, PString name)
{
    auto source = Movie::PmvieNew(false, parent->Pmcc());
    auto movie = Movie::PmvieNew(false, parent->Pmcc());
    bool ok = source && movie;
    for (auto document : {source, movie})
    {
        if (!ok)
            break;
        auto resources = NewPrivateMovieResources();
        MovieSoundFixtureAccess::Data(document)->resources = resources;
        document->SetDirty();
        ok = resources && !resources->services.objects.state && document->FAutoSave() && document->FNewScenInsCore(0);
    }
    Filename path;
    const bool havePath = path.FGetTemp() && path.FChangeFtg(kftg3mm);
    ChunkNumber imported = 0, copied = 0;
    ChildChunkID child = 0;
    if (ok && havePath)
    {
        auto resources = static_cast<MMResourceCache *>(MovieSoundFixtureAccess::Data(source)->resources);
        const auto title = name ? EngineSound::ImportTitle(*name) : MMStringValue{};
        ok = ImportFixtureSound(source, input, style, &imported, name ? &title : nullptr) &&
             CopyFixtureSound(movie, resources, imported, &copied);
        if (ok)
        {
            MMTag tag{ksidUseCrf, resources, kctgMsnd, imported};
            const auto services = movie->SoundServices();
            mm_tag_dup(&tag, services.tags);
            ok = mm_movie_sound_save(&tag, &services) && tag.number == copied &&
                 mm_movie_sound_child(copied, &child, &services);
            if (ok)
            {
                const MMSceneSoundTag cue{child, tag};
                ok = movie->Pscen()->FAddSndCoreTagc(false, false, kvlmFull, style, 1, &cue) &&
                     movie->FSaveToFni(&path, true);
            }
            mm_tag_close(&tag, services.tags);
        }
    }
    ReleasePpo(&movie);
    ReleasePpo(&source);
    if (ok && havePath)
    {
        MovieStateFixture loaded;
        const auto services = EngineMovieHost::OwnerServices();
        ok = loaded.Load(path, cnoNil, services) && loaded.sceneCount == 1;
        if (ok)
        {
            auto resources = static_cast<MMResourceCache *>(loaded.resources);
            const auto chunks = mm_resource_cache_chunks(resources);
            MMU32 scene, number;
            ok = mm_chunk_link_number(&chunks, kctgMvie, loaded.movieNumber, 0, kctgScen, &scene) == MM_CHUNK_OK &&
                 mm_chunk_link_number(&chunks, kctgScen, scene, child, kctgMsnd, &number) == MM_CHUNK_OK;
            if (ok)
            {
                const MMTag tag{ksidUseCrf, resources, kctgMsnd, number};
                const auto lookup = EngineSound::Lookup();
                MMSoundOwner *sound = nullptr;
                mm_sound_lookup_status(&tag, resources, &lookup, &sound);
                auto localSound = mm_sound_lookup(&tag, &lookup);
                String title;
                ok = sound && localSound == sound && EngineSound::Valid(sound) && EngineSound::Style(sound) == style &&
                     ReadResourceName(resources, kctgMsnd, number, &title) && title.FEqual(name);
                mm_sound_owner_release(localSound);
                mm_sound_owner_release(sound);
            }
        }
    }
    if (havePath && path.TExists() != tNo)
        path.FDelete();
    return ok && havePath;
}

static bool TestMovieSoundIntegration(PMovie parent)
{
    FILE *snapshot=nullptr;
    if (const char *path=std::getenv("MM_MOVIE_SOUND_SNAPSHOT"))
        if (!(snapshot=std::fopen(path,"wb"))) return false;
    auto record=[&](const void *p,size_t n) { return !snapshot || std::fwrite(p,1,n,snapshot)==n; };
    auto graph=[&](MMResourceCache *resources,ChunkTagOrType type,ChunkNumber number) {
        const auto chunks = mm_resource_cache_chunks(resources);
        MMU32 position;
        MMChunkEntry entry;
        if (mm_chunk_find(&chunks, type, number, &position) != MM_CHUNK_OK ||
            mm_chunk_at(&chunks, position, &entry) != MM_CHUNK_OK)
            return false;
        LegacyLong count = entry.child_count; if (!record(&count,sizeof(count))) return false;
        for (long i=0;i<count;++i)
        { MMChunkChild child; if (mm_chunk_child_at(&chunks,position,i,&child) != MM_CHUNK_OK) return false;
          LegacyLong row[]={static_cast<LegacyLong>(child.type),static_cast<LegacyLong>(child.number),static_cast<LegacyLong>(child.slot)};
          if (!record(row,sizeof(row))) return false; }
        return true;
    };
    bool ok=true;
    for (int mode=0;ok && mode<64;++mode)
    {
        auto movie=Movie::PmvieNew(false,parent->Pmcc(),nullptr,cnoNil); MMResourceCache *resource=nullptr;
        auto source=ChunkyFile::PcflCreateTemp(); auto external=source?ChunkyResourceFile::PcrfNew(source,0):nullptr;
        ok=movie && external && movie->FNewScenInsCore(0) && movie->FNewScenInsCore(1) && movie->FSwitchScen(0) && movie->FAutoSave() && movie->FEnsureAutosave(&resource);
        auto data=movie?MovieSoundFixtureAccess::Data(movie):nullptr;
        const MovieArchiveFixture archive(resource);
        ChunkNumber sounds[3]={},foreign[3]={},other=0,sub=0; byte dummy=0;
        ChunkNumber scene;
        ok=ok && archive.Link(kctgMvie,data->movieNumber,0,kctgScen,&scene);
        for (int i=0;ok && i<3;++i) ok=archive.AddBytes(&dummy,1,kctgMsnd,&sounds[i]) && source->FAddPv(&dummy,1,kctgMsnd,&foreign[i]);
        ok=ok && archive.AddBytes(&dummy,1,kctgMtrl,&other) && archive.Adopt(kctgScen,scene,kctgMtrl,other,1);
        if (ok && (mode&1)) ok=archive.Adopt(kctgScen,scene,kctgMsnd,sounds[0],0);
        if (ok && (mode&2)) ok=archive.Adopt(kctgMvie,data->movieNumber,kctgMsnd,sounds[0],2);
        if (ok && (mode&4)) ok=archive.Adopt(kctgScen,scene,kctgMsnd,sounds[1],2);
        if (ok && (mode&16)) ok=archive.AddChild(kctgMsnd,sounds[2],0,1,kctgWave,&sub);
        int haveValid=0;
        bool unused=false,unusedFast=false; ChildChunkID child=777,repeat=888;
        if (ok)
        {
            const auto services = movie->SoundServices();
            unused = mm_movie_sound_unused(&haveValid, &services) != 0;
            unusedFast = mm_movie_sound_unused(nullptr, &services) != 0;
            ok = unused && unusedFast && haveValid == ((mode & 16) != 0) &&
                 mm_movie_sound_child(sounds[2], &child, &services) &&
                 mm_movie_sound_child(sounds[2], &repeat, &services) && child == repeat;
        }
        MMTag tag={((mode&32)?1:ksidUseCrf),(mode&4)?external->CoreCache():resource,kctgMsnd,(mode&8)?sounds[2]:999999};
        bool resolved=false,missing=false,adopted=false,saved=false,copied=false; ChunkNumber copyNumber=999999;
        if (ok)
        {
            const auto services = movie->SoundServices();
            mm_tag_dup(&tag, services.tags);
            resolved=mm_movie_sound_resolve(&tag,child,(mode&2)?scene:MM_SOUND_NO_SCENE,
                                            (mode&1)?resource:nullptr,&services)!=0;
            missing=mm_movie_sound_resolve(&tag,999999,scene,resource,&services)!=0;
            ok=resolved && missing==((mode&32)!=0);
            const auto edit = mm_resource_cache_writer(resource).edit;
            adopted = mm_movie_sound_adopt(&edit, scene, &services) != 0;
            ok = ok && adopted;
            MMTag transfer={ksidUseCrf,external->CoreCache(),kctgMsnd,foreign[0]};
            mm_tag_dup(&transfer, services.tags);
            saved=mm_movie_sound_save(&transfer, &services); ok=ok && saved;
            copied=CopyFixtureSound(movie,external->CoreCache(),foreign[1],&copyNumber); ok=ok && copied;
            LegacyLong row[]={mode,unused,haveValid,unusedFast,static_cast<LegacyLong>(child),static_cast<LegacyLong>(repeat),resolved,missing,adopted,saved,copied,
                static_cast<LegacyLong>(copyNumber),tag.sid,static_cast<LegacyLong>(tag.number),tag.cache==resource,tag.cache==external->CoreCache(),
                static_cast<LegacyLong>(transfer.number),transfer.cache==resource,resource->references->count,external->CactRef(),movie->FQueryGCSndsOnClose()};
            ok=record(row,sizeof(row)) && graph(resource,kctgMvie,data->movieNumber) && graph(resource,kctgScen,scene) && ok;
            mm_tag_close(&transfer, services.tags);
            mm_tag_close(&tag, services.tags);
        }
        ReleasePpo(&movie); ReleasePpo(&external); ReleasePpo(&source); vpers->Clear();
        if (!ok) std::fprintf(stderr,"Movie sound fixture failed at mode %d\n",mode);
    }
    for (int mode=0;ok && mode<4;++mode)
    {
        auto movie=Movie::PmvieNew(false,parent->Pmcc(),nullptr,cnoNil); MMResourceCache *resource=nullptr;
        Filename filename; auto temporary=FileObject::PfilCreateTemp(); if (temporary) temporary->GetFni(&filename);
        ok=movie && temporary; ReleasePpo(&temporary);
        ok=ok && filename.FChangeFtg((mode&1)?kftgMidi:kftgWave) && movie->FNewScenInsCore(0) && movie->FAutoSave() && movie->FEnsureAutosave(&resource);
        auto input=ok?FileObject::PfilCreate(&filename):nullptr; if (input) input->SetTemp();
        std::vector<byte> bytes;
        if (mode&1)
        {
            const byte midi[]={'M','T','h','d',0,0,0,6,0,0,0,1,0,96,'M','T','r','k',0,0,0,12,0,0x90,60,64,96,0x80,60,0,0,0xff,0x2f,0};
            bytes.assign(midi,midi+sizeof(midi));
        }
        else
        {
            bytes.resize(44+8192);
            auto word=[&](int at,unsigned value,int count) { for (int i=0;i<count;++i) bytes[at+i]=byte(value>>(i*8)); };
            std::memcpy(bytes.data(),"RIFF",4); word(4,static_cast<unsigned>((bytes.size)()-8),4); std::memcpy(bytes.data()+8,"WAVEfmt ",8);
            word(16,16,4); word(20,1,2); word(22,1,2); word(24,22050,4); word(28,44100,4); word(32,2,2); word(34,16,2);
            std::memcpy(bytes.data()+36,"data",4); word(40,8192,4);
            for (int i=0;i<4096;++i) word(44+i*2,unsigned((i%32)*128),2);
        }
#ifdef MM_TEST_NATIVE_AUDIOMAN
        if (mode == 0)
            ok = ok && TestClassicWaveCache(bytes);
#endif
        if (mode>=2) bytes.resize(3);
        ok=ok && input && input->FWriteRgb(bytes.data(),static_cast<long>((bytes.size)()),0);
        ChunkNumber output=0x12341234; String name; name.SetSzs(PszLit("Imported fixture"));
        if (ok)
        {
            const auto title = EngineSound::ImportTitle(name);
            const bool beforeGc=movie->FQueryGCSndsOnClose(); bool imported=ImportFixtureSound(movie,input,stySfx,&output,&title);
            const auto services = movie->SoundServices();
            int valid = 0;
            const bool unused = mm_movie_sound_unused(&valid, &services) != 0;
            LegacyLong row[]={100+mode,imported,beforeGc,movie->FQueryGCSndsOnClose(),static_cast<LegacyLong>(output),unused,valid};
            bool expected=mode<2;
#if defined(WIN) && !defined(KAUAI_SDL3) && !defined(MM_TEST_NATIVE_AUDIOMAN)
            expected=mode==1; /* The fallback AudioMan implementation is an E_NOTIMPL stub. */
#endif
            ok=imported==expected && record(row,sizeof(row)) && graph(resource,kctgMvie,MovieSoundFixtureAccess::Data(movie)->movieNumber);
            if (ok && expected)
                ok = TestPrivateSoundRoundTrip(parent, input, (mode & 1) ? styMidi : stySfx, &name);
        }
        ReleasePpo(&input); ReleasePpo(&movie); vpers->Clear();
        if (!ok) std::fprintf(stderr,"Physical sound import fixture failed at mode %d\n",mode);
    }
    if (snapshot) ok=std::fclose(snapshot)==0 && ok; return ok;
}
#endif
