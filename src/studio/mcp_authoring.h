/* Copyright (c) 3DMMForever contributors. Licensed under the MIT License. */
// Included inside mcp's implementation namespace, after its JSON helpers.
// Author through the same scene/actor APIs as Studio; never patch saved bytes.

static PMovie AuthorMovie()
{
    auto studio = vpapp->Pstdio();
    auto movie = studio ? studio->Pmvie() : nullptr;
    return movie && !movie->FPlaying() && !vpcex->PgobTracking() ? movie : nullptr;
}

static bool AuthorFilename(const std::string &utf8, Filename *filename)
{
    std::basic_string<KauaiFiles::PathChar> native;
    if (utf8.find('\0') != std::string::npos || !KauaiFiles::NativePathFromUtf8(utf8, native) || native.empty() ||
        native.size() > kcchMaxStn)
        return false;
    String text;
    text.SetRgch(reinterpret_cast<achar *>(&native[0]), static_cast<LegacyLong>(native.size()));
    return filename->FBuildFromPath(&text);
}

static std::string AuthorName(String &name)
{
    std::string result;
    KauaiFonts::NameToUtf8({name.Prgch(), static_cast<std::size_t>(name.Cch()),
                            sizeof(achar) == 2 ? KauaiFonts::Encoding::utf16 : KauaiFonts::Encoding::legacyBytes},
                           result);
    return result;
}

static JVal AuthorVector(double x, double y, double z)
{
    JVal values = JVal::MkArr();
    for (double value : {x, y, z})
        values.a->push_back(JVal::MkDbl(value));
    return values;
}

static bool AuthorReadVector(const JVal *value, double *values, double minimum, double maximum)
{
    if (!value || !value->IsArr() || value->a->size() != 3)
        return false;
    for (int axis = 0; axis < 3; ++axis)
    {
        const auto &number = (*value->a)[axis];
        if (number.t != JT::Int && number.t != JT::Dbl)
            return false;
        values[axis] = number.t == JT::Int ? double(number.i) : number.d;
        if (!std::isfinite(values[axis]) || values[axis] < minimum || values[axis] > maximum)
            return false;
    }
    return true;
}

static JVal AuthorActorInfo(PActor actor)
{
    JVal result = JVal::MkObj();
    String name;
    actor->GetName(&name);
    result.Set("actor_id", JVal::MkInt(actor->Arid()));
    result.Set("name", JVal::MkStr(AuthorName(name)));
    const auto origin = mm_body_origin(&mm_body_owner_state(actor->Pbody())->shape);
    result.Set("position", AuthorVector(BrScalarToFloat(origin.dxr), BrScalarToFloat(origin.dyr),
                                        BrScalarToFloat(origin.dzr)));
    const auto &pose = actor->EvaluatedFrameState().transform;
    const double scale = BrScalarToFloat(pose.rScaleStep);
    result.Set("scale", JVal::MkDbl(scale));
    result.Set("stretch", AuthorVector(BrScalarToFloat(pose.aevpull.rScaleX), BrScalarToFloat(pose.aevpull.rScaleY),
                                       BrScalarToFloat(pose.aevpull.rScaleZ)));
    JVal matrix = JVal::MkArr();
    for (int row = 0; row < 3; ++row)
        matrix.a->push_back(AuthorVector(BrScalarToFloat(pose.bmat34Cur.m[row][0]),
                                         BrScalarToFloat(pose.bmat34Cur.m[row][1]),
                                         BrScalarToFloat(pose.bmat34Cur.m[row][2])));
    result.Set("rotation_matrix", std::move(matrix));
    RC bounds;
    actor->GetRcBounds(&bounds);
    result.Set("screen_bounds", AuthorVector(bounds.xpLeft, bounds.ypTop, bounds.Dxp()));
    result.Set("screen_height", JVal::MkInt(bounds.Dyp()));
    const int count = mm_body_owner_state(actor->Pbody())->shape.part_count;
    result.Set("parts", JVal::MkInt(count));
    double largestVolume = -1;
    for (int part = 0; part < count; ++part)
    {
        const auto model = mm_brender_body_part(actor->Pbody(), part)->model;
        if (model)
        {
            const double dx = BrScalarToFloat(model->bounds.max.v[0] - model->bounds.min.v[0]);
            const double dy = BrScalarToFloat(model->bounds.max.v[1] - model->bounds.min.v[1]);
            const double dz = BrScalarToFloat(model->bounds.max.v[2] - model->bounds.min.v[2]);
            if (dx * dy * dz <= largestVolume)
                continue;
            largestVolume = dx * dy * dz;
            result.Set("model_size", AuthorVector(dx, dy, dz));
            result.Set("model_center",
                       AuthorVector(BrScalarToFloat((model->bounds.max.v[0] + model->bounds.min.v[0]) / 2),
                                    BrScalarToFloat((model->bounds.max.v[1] + model->bounds.min.v[1]) / 2),
                                    BrScalarToFloat((model->bounds.max.v[2] + model->bounds.min.v[2]) / 2)));
        }
    }
    BRA rx, ry, rz;
    mm_brender_template_rest(actor->Ptmpl(), &rx, &ry, &rz);
    result.Set("rest_rotation", AuthorVector(BrScalarToFloat(BrAngleToDegree(rx)), BrScalarToFloat(BrAngleToDegree(ry)),
                                             BrScalarToFloat(BrAngleToDegree(rz))));
    return result;
}

static int authorDeferredRefresh = 0;
static void AuthorRefresh(PMovie movie)
{
    const MMMovieAuthoringRefreshServices services{
        movie,
        [](void *context) { static_cast<PMovie>(context)->InvalViewsAndScb(); },
        [](void *context) { static_cast<PMovie>(context)->Pmcc()->UpdateScrollbars(); },
        [](void *) { vpappb->UpdateMarked(); }};
    mm_movie_edit_publish_authoring(movie->SaveState(), movie->Pbwld()->RenderState(), authorDeferredRefresh, &services);
}

static JVal Tool_ListAssets(const JVal &args)
{
    const auto kindValue = args.Get("kind");
    const auto kind = kindValue ? kindValue->AsStr() : "props";
    ChunkTagOrType category = kind == "props"         ? kctgPrth
                              : kind == "actors"      ? kctgTmth
                              : kind == "backgrounds" ? kctgBkth
                              : kind == "materials"   ? kctgMtth
                                                      : ctgNil;
    if (category == ctgNil)
        return ContentError("kind must be props, actors, backgrounds or materials");
    ChunkIdentification root{category, cnoNil};
    auto list = BrowserContentList::PbclNew(nullptr, &root, ctgNil, nullptr, true);
    if (!list)
        return ContentError("Cannot enumerate original asset catalog");
    JVal result = JVal::MkArr();
    for (long i = 0; i < list->IthdMac(); ++i)
    {
        ThumbnailDescriptor descriptor;
        list->GetThd(i, &descriptor);
        String name;
        if (kind == "props" || kind == "actors")
        {
            auto asset = vptagm->FetchTemplate(descriptor.tag);
            if (!asset)
            {
                ReleasePpo(&list);
                return ContentError("Cannot read a template in the catalog");
            }
            name.SetSt(static_cast<PPascalString>(mm_template_owner_name(asset).buffer));
            mm_template_owner_release(asset);
        }
        else if (kind == "backgrounds")
        {
            auto asset = vptagm->FetchBackground(descriptor.tag);
            if (!asset)
            {
                ReleasePpo(&list);
                return ContentError("Cannot read a background in the catalog");
            }
            name.SetSt(static_cast<PPascalString>(mm_background_owner_name(asset).buffer));
            mm_background_owner_release(asset);
        }
        else
            name.FFormatSz(PszLit("Material %d"), static_cast<LegacyLong>(descriptor.tag.number));
        JVal item = JVal::MkObj();
        item.Set("name", JVal::MkStr(AuthorName(name)));
        item.Set("sid", JVal::MkInt(descriptor.tag.sid));
        item.Set("cno", JVal::MkInt(descriptor.tag.number));
        result.a->push_back(std::move(item));
    }
    ReleasePpo(&list);
    return _WrapInfoAsContent(result);
}

static JVal Tool_CreateScene(const JVal &args)
{
    auto movie = AuthorMovie();
    const auto number = args.Get("background_cno"), source = args.Get("sid");
    if (!movie || !number || !number->IsInt() || number->AsInt() < 0 || number->AsInt() > UINT32_MAX ||
        (source && (!source->IsInt() || source->AsInt() < 1 || source->AsInt() > INT32_MAX)))
        return ContentError("An idle movie and a valid background tag are required");
    TAG tag{source ? LegacyLong(source->AsInt()) : 2, nullptr, kctgBkgd, ChunkNumber(number->AsInt())};
    if (!movie->FAddScen(&tag))
        return ContentError("Cannot add the requested background");
    AuthorRefresh(movie);
    BMAT34 camera;
    BRS nearPlane, farPlane;
    BRA fieldOfView;
    movie->Pbwld()->GetCamera(&camera, &nearPlane, &farPlane, &fieldOfView);
    JVal result = JVal::MkObj(), matrix = JVal::MkArr();
    for (int row = 0; row < 4; ++row)
        matrix.a->push_back(AuthorVector(BrScalarToFloat(camera.m[row][0]), BrScalarToFloat(camera.m[row][1]),
                                         BrScalarToFloat(camera.m[row][2])));
    result.Set("scene", JVal::MkInt(movie->Iscen() + 1));
    result.Set("camera_matrix", std::move(matrix));
    result.Set("fov_degrees", JVal::MkDbl(BrScalarToFloat(BrAngleToDegree(fieldOfView))));
    return _WrapInfoAsContent(result);
}

static JVal Tool_EditFrame(const JVal &args)
{
    auto movie = AuthorMovie();
    const auto value = args.Get("frame");
    if (!movie || !movie->Pscen() || !value || !value->IsInt() || value->AsInt() < 1 || value->AsInt() > 100000)
        return ContentError("An idle scene and a one-based frame in 1..100000 are required");
    auto scene = movie->Pscen();
    MMSceneRuntimeServices runtime;
    Scene::BindRuntime(scene, &runtime);
    if (!mm_scene_goto(scene->NfrmFirst() + long(value->AsInt()) - 1, &runtime))
        return ContentError("Cannot edit that frame");
    AuthorRefresh(movie);
    JVal result = JVal::MkObj();
    result.Set("frame", JVal::MkInt(scene->Nfrm() - scene->NfrmFirst() + 1));
    result.Set("last_frame", JVal::MkInt(scene->NfrmLast() - scene->NfrmFirst() + 1));
    return _WrapInfoAsContent(result);
}

static JVal Tool_SelectScene(const JVal &args)
{
    auto movie = AuthorMovie();
    const auto value = args.Get("scene");
    if (!movie || !value || !value->IsInt() || value->AsInt() < 1 || value->AsInt() > movie->Cscen())
        return ContentError("An idle movie and an existing one-based scene are required");
    if (!movie->FSwitchScen(long(value->AsInt()) - 1))
        return ContentError("Cannot select that scene");
    movie->InvalViewsAndScb();
    movie->Pmcc()->UpdateScrollbars();
    vpappb->UpdateMarked();
    return ContentText("Scene selected.");
}

static JVal Tool_SetFramePause(const JVal &args)
{
    auto movie = AuthorMovie();
    const auto kind = args.Get("kind"), milliseconds = args.Get("ms");
    if (!movie || !movie->Pscen() || !kind || !kind->IsStr() ||
        (milliseconds && (!milliseconds->IsInt() || milliseconds->AsInt() < 0 || milliseconds->AsInt() > 3600000)))
        return ContentError("Supply an idle scene and pause kind none, sound, click or time (with ms)");
    const auto name = kind->AsStr();
    const WaitReason reason = name == "none"    ? witNil
                              : name == "sound" ? witUntilSnd
                              : name == "click" ? witUntilClick
                                                : witForTime;
    if ((name != "none" && name != "sound" && name != "click" && name != "time") ||
        (name == "time" ? !milliseconds || milliseconds->AsInt() == 0 : milliseconds && milliseconds->AsInt() != 0))
        return ContentError("time requires ms in 1..3600000; other kinds do not take a duration");
    if (!movie->Pscen()->FPause(reason, milliseconds ? long(milliseconds->AsInt()) : 0))
        return ContentError("Cannot set frame pause");
    AuthorRefresh(movie);
    return ContentText("Native frame pause set.");
}

static bool AuthorTextBytes(const std::string &text, std::vector<std::uint8_t> *encoded)
{
    std::string native;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '\n' && i && text[i - 1] == '\r')
            continue;
        if (text[i] == '\n' || text[i] == '\r')
        {
            native.push_back('\r');
#ifdef WIN
            native.push_back('\n');
#endif
        }
        else
            native.push_back(text[i]);
    }
    return KauaiFonts::NameFromUtf8(
        native, sizeof(achar) == 2 ? KauaiFonts::Encoding::utf16 : KauaiFonts::Encoding::legacyBytes, *encoded);
}

static JVal Tool_EditTextBox(const JVal &args)
{
    auto movie = AuthorMovie();
    const auto index = args.Get("index"), text = args.Get("text"), align = args.Get("align");
    if (!movie || !movie->Pscen() || !index || !index->IsInt() || index->AsInt() < 1 ||
        index->AsInt() > movie->Pscen()->Ctbox() || !text || !text->IsStr() || text->AsStr().empty() ||
        text->AsStr().size() > 4096 || text->AsStr().find('\0') != std::string::npos ||
        (align &&
         (!align->IsStr() || (align->AsStr() != "left" && align->AsStr() != "center" && align->AsStr() != "right"))))
        return ContentError("Supply an existing one-based text-box index, text and optional left/center/right align");
    std::vector<std::uint8_t> encoded;
    if (!AuthorTextBytes(text->AsStr(), &encoded))
        return ContentError("Text cannot be represented by the legacy movie format");
    auto caption = movie->Pscen()->PtboxFromItbox(long(index->AsInt()) - 1);
    CHP chp;
    PAP pap;
    caption->FetchChp(0, &chp);
    caption->FetchPap(0, &pap);
    if (align)
        pap.jc = align->AsStr() == "center" ? jcCenter : align->AsStr() == "right" ? jcRight : jcLeft;
    if (!caption->FReplaceRgch(encoded.data(), long(encoded.size() / sizeof(achar)), 0, caption->CpMac() - 1, &chp) ||
        !caption->FApplyPap(0, caption->CpMac(), &pap, nullptr))
        return ContentError("Cannot edit text box");
    AuthorRefresh(movie);
    return ContentText("Native text box edited; bounds, lifetime and first-character style retained.");
}

static JVal Tool_CreateTextBox(const JVal &args)
{
    auto movie = AuthorMovie();
    const auto text = args.Get("text"), bounds = args.Get("bounds"), fontSize = args.Get("font_size");
    const auto bold = args.Get("bold"), color = args.Get("color");
    const auto lastFrame = args.Get("last_frame"), alignment = args.Get("align"), font = args.Get("font");
    if (!movie || !movie->Pscen() || !text || !text->IsStr() || text->AsStr().empty() || text->AsStr().size() > 4096 ||
        text->AsStr().find('\0') != std::string::npos || !bounds || !bounds->IsArr() || bounds->a->size() != 4 ||
        (fontSize && (!fontSize->IsInt() || fontSize->AsInt() < 6 || fontSize->AsInt() > 120)) ||
        (bold && bold->t != JT::Bool) ||
        (lastFrame &&
         (!lastFrame->IsInt() || lastFrame->AsInt() < movie->Pscen()->Nfrm() - movie->Pscen()->NfrmFirst() + 1 ||
          lastFrame->AsInt() > movie->Pscen()->NfrmLast() - movie->Pscen()->NfrmFirst() + 1)) ||
        (alignment && (!alignment->IsStr() || (alignment->AsStr() != "left" && alignment->AsStr() != "center" &&
                                               alignment->AsStr() != "right"))) ||
        (font && (!font->IsStr() || font->AsStr().empty() || font->AsStr().size() > 200 ||
                  font->AsStr().find('\0') != std::string::npos)))
        return ContentError("Supply text, bounds [left, top, right, bottom], and optional font_size 6..120/bold/color");
    long coordinates[4];
    for (int i = 0; i < 4; ++i)
    {
        const auto &v = (*bounds->a)[i];
        if (!v.IsInt() || v.AsInt() < 0 || v.AsInt() > (i % 2 ? 306 : 544))
            return ContentError("Text box bounds must lie in the 544 by 306 movie canvas");
        coordinates[i] = long(v.AsInt());
    }
    if (coordinates[2] - coordinates[0] < 26 || coordinates[3] - coordinates[1] < 12)
        return ContentError("Text box bounds are too small");
    unsigned rgb = 0xffffff;
    if (color)
    {
        if (!color->IsStr() || color->AsStr().size() != 7 || color->AsStr()[0] != '#')
            return ContentError("color must be #RRGGBB");
        rgb = 0;
        for (char c : color->AsStr().substr(1))
        {
            if (!std::isxdigit(static_cast<unsigned char>(c)))
                return ContentError("color must be #RRGGBB");
            rgb = (rgb << 4) | (c <= '9' ? c - '0' : std::tolower(static_cast<unsigned char>(c)) - 'a' + 10);
        }
    }
    std::vector<std::uint8_t> encoded;
    if (!AuthorTextBytes(text->AsStr(), &encoded))
        return ContentError("Text cannot be represented by the legacy movie format");
    long fontIndex = -1;
    if (font)
    {
        std::vector<std::uint8_t> name;
        if (!KauaiFonts::NameFromUtf8(
                font->AsStr(), sizeof(achar) == 2 ? KauaiFonts::Encoding::utf16 : KauaiFonts::Encoding::legacyBytes,
                name))
            return ContentError("Invalid font name");
        String label;
        label.SetRgch(reinterpret_cast<achar *>(name.data()), long(name.size() / sizeof(achar)));
        if (!vntl.FGetOnn(&label, &fontIndex))
            return ContentError("Font is not installed");
    }
    RC rectangle(coordinates[0], coordinates[1], coordinates[2], coordinates[3]);
    auto caption = TextBox::PtboxNew(movie->Pscen(), &rectangle, true);
    if (!caption)
        return ContentError("Cannot create text box");
    CHP chp;
    caption->FetchChp(0, &chp);
    chp.dypFont = fontSize ? long(fontSize->AsInt()) : 18;
    chp.acrFore.Set(byte(rgb >> 16), byte(rgb >> 8), byte(rgb));
    chp.acrBack = kacrClear;
    chp.grfont = bold && bold->AsBool() ? fontBold : 0;
    if (fontIndex >= 0)
        chp.onn = fontIndex;
    PAP pap;
    caption->FetchPap(0, &pap);
    if (alignment)
        pap.jc = alignment->AsStr() == "center" ? jcCenter : alignment->AsStr() == "right" ? jcRight : jcLeft;
    const bool added = movie->Pscen()->FAddTbox(caption);
    bool ok = added && caption->FReplaceRgch(encoded.data(), long(encoded.size() / sizeof(achar)), 0, 0, &chp, &pap);
    if (ok)
        ok = caption->FApplyPap(0, caption->CpMac(), &pap, nullptr);
    if (ok && lastFrame)
    {
        ok = caption->FGotoFrame(movie->Pscen()->NfrmFirst() + long(lastFrame->AsInt()));
        if (ok)
        {
            caption->HideCore();
            ok = caption->FGotoFrame(movie->Pscen()->Nfrm());
        }
    }
    if (added && !ok)
    {
        movie->Pscen()->FRemTboxCore(caption);
        movie->ClearUndo();
    }
    ReleasePpo(&caption);
    if (!ok)
        return ContentError("Cannot insert text box");
    AuthorRefresh(movie);
    return ContentText("Native text box created at the current frame.");
}

static JVal Tool_CreateActor(const JVal &args)
{
    auto movie = AuthorMovie();
    const auto number = args.Get("template_cno"), source = args.Get("sid"), name = args.Get("name");
    if (!movie || !movie->Pscen() || !number || !number->IsInt() || number->AsInt() < 0 ||
        number->AsInt() > UINT32_MAX ||
        (source && (!source->IsInt() || source->AsInt() < 1 || source->AsInt() > INT32_MAX)) ||
        (name && (!name->IsStr() || name->AsStr().empty() || name->AsStr().size() > 200)))
        return ContentError("An idle scene, template tag and optional nonempty name are required");
    String label;
    if (name)
    {
        std::vector<std::uint8_t> encoded;
        if (name->AsStr().find('\0') != std::string::npos ||
            !KauaiFonts::NameFromUtf8(
                name->AsStr(), sizeof(achar) == 2 ? KauaiFonts::Encoding::utf16 : KauaiFonts::Encoding::legacyBytes,
                encoded))
            return ContentError("Name cannot be represented by the legacy movie format");
        label.SetRgch(reinterpret_cast<achar *>(encoded.data()),
                      static_cast<LegacyLong>(encoded.size() / sizeof(achar)));
    }
    TAG tag{source ? LegacyLong(source->AsInt()) : 2, nullptr, kctgTmpl, ChunkNumber(number->AsInt())};
    if (!movie->FInsActr(&tag))
        return ContentError("Cannot create the requested actor or prop");
    auto scene = movie->Pscen();
    auto actor = scene->PactrSelected();
    const auto id = actor->Arid();
    const bool registered = movie->FAddToRollCall(actor, name ? &label : nullptr);
    const char *error = nullptr;
    if (!registered)
        error = "Cannot register the new actor";
    else if (name && !movie->FNameActr(id, &label))
        error = "Cannot name the new actor";
    else if (!scene->FRecordActrAdd(actor))
        error = "Cannot record actor creation undo";
    if (error)
    {
        if (registered)
            movie->RemFromRollCall(actor);
        scene->RemActrCore(id);
        return ContentError(error);
    }
    movie->Pmcc()->EnableActorTools();
    AuthorRefresh(movie);
    return _WrapInfoAsContent(AuthorActorInfo(actor));
}

static bool AuthorColor(PMovie movie, PActor actor, unsigned rgb, bool shaded)
{
    RC pixel(0, 0, 1, 1);
    Color colors[256];
    auto port = GraphicsPort::PgptNewOffscreen(&pixel, 8);
    const bool paletteOk = port && port->FGetIndexedPalette(colors);
    ReleasePpo(&port);
    if (!paletteOk)
        return false;
    long nearest = 0;
    long best = INT32_MAX;
    for (int i = 0; i < 256; ++i)
    {
        const long r = long((rgb >> 16) & 255) - colors[i].bRed;
        const long g = long((rgb >> 8) & 255) - colors[i].bGreen;
        const long b = long(rgb & 255) - colors[i].bBlue;
        const long distance = r * r + g * g + b * b;
        if (distance < best)
        {
            best = distance;
            nearest = i;
        }
    }
    // Reuse the original shaded palette ramps for a solid colour. In an
    // indexed renderer RGB alone does not choose the material's ramp.
    long base = nearest, range = 0;
    ChunkIdentification materialRoot{kctgMtth, cnoNil};
    auto catalog = shaded ? BrowserContentList::PbclNew(nullptr, &materialRoot, ctgNil, nullptr, true) : nullptr;
    long rampDistance = INT32_MAX;
    for (long i = 0; catalog && i < catalog->IthdMac(); ++i)
    {
        ThumbnailDescriptor descriptor;
        catalog->GetThd(i, &descriptor);
        TAG tag;
        TagFromCore(&tag, descriptor.tag);
        auto existing = static_cast<PMaterial_MTRL>(vptagm->FetchResource(&tag, mm_brender_material_read, mm_material_owner_services()));
        if (!existing)
            continue;
        MMMaterialAppearance material;
        mm_material_owner_read_view(existing, &material);
        if (!material.textured && material.index_base + material.index_range < 256)
        {
            const auto &color = colors[material.index_base + material.index_range];
            const long r = long((rgb >> 16) & 255) - color.bRed;
            const long g = long((rgb >> 8) & 255) - color.bGreen;
            const long b = long(rgb & 255) - color.bBlue;
            const long distance = r * r + g * g + b * b;
            if (distance < rampDistance)
            {
                rampDistance = distance;
                base = material.index_base;
                range = material.index_range;
            }
        }
        mm_material_owner_release(existing);
    }
    ReleasePpo(&catalog);
    // Black facial details need the nearest dark entry, rather than the
    // light end of a brown shading ramp.
    if (((rgb >> 16) & 255) < 48 && ((rgb >> 8) & 255) < 48 && (rgb & 255) < 48)
    {
        base = nearest;
        range = 0;
    }
    MMResourceCache *resources;
    if (!movie->FEnsureAutosave(&resources))
        return false;
    ChunkNumber materialNumber;
    MMMaterialDescription material = {};
    material.colour = rgb;
    material.ambient = BR_UFRACTION(.35);
    material.diffuse = BR_UFRACTION(.65);
    material.index_base = base;
    material.index_range = range;
    material.power = BR_SCALAR(50);
    const auto writer = mm_resource_cache_writer(resources);
    if (!mm_material_archive_add(&writer, &material, &materialNumber))
        return false;
    TAG tag{0, resources, kctgMtrl, materialNumber};
    for (long set = 0; set < mm_body_owner_state(actor->Pbody())->shape.set_count; ++set)
        if (!actor->FSetCostumeCore(set, &tag, 0, tNo))
            return false;
    return true;
}

static JVal Tool_TransformActor(const JVal &args)
{
    auto movie = AuthorMovie();
    const auto id = args.Get("actor_id");
    if (!movie || !movie->Pscen() || !id || !id->IsInt() || id->AsInt() < 0 || id->AsInt() > INT32_MAX)
        return ContentError("An idle scene and a valid actor_id are required");
    auto actor = movie->Pscen()->PactrFromArid(long(id->AsInt()));
    if (!actor || !actor->FOnStage())
        return ContentError("Actor is not on stage at this frame");
    const auto position = args.Get("position"), offset = args.Get("offset"), rotation = args.Get("rotation");
    const auto scale = args.Get("scale"), stretch = args.Get("stretch"), color = args.Get("color");
    const auto shaded = args.Get("shaded");
    if (shaded && (shaded->t != JT::Bool || !color))
        return ContentError("shaded requires a color and must be boolean");
    double pos[3], delta[3], angles[3], pulls[3];
    double factor = 1;
    unsigned rgb = 0;
    if ((position && offset) || (position && !AuthorReadVector(position, pos, -8000, 8000)) ||
        (offset && !AuthorReadVector(offset, delta, -8000, 8000)) ||
        (rotation && !AuthorReadVector(rotation, angles, -36000, 36000)) ||
        (stretch && !AuthorReadVector(stretch, pulls, .25, 4)))
        return ContentError("Supply finite xyz vectors; position/offset are exclusive, stretch is .25..4");
    if (scale)
    {
        if (scale->t != JT::Int && scale->t != JT::Dbl)
            return ContentError("scale must be a number");
        factor = scale->t == JT::Int ? double(scale->i) : scale->d;
        if (!std::isfinite(factor) || factor < .25 || factor > 10)
            return ContentError("scale must be .25..10");
    }
    if (color)
    {
        const auto text = color->AsStr();
        if (text.size() != 7 || text[0] != '#')
            return ContentError("color must be #RRGGBB");
        for (std::size_t i = 1; i < 7; ++i)
        {
            const char c = text[i];
            const int digit = c >= '0' && c <= '9'   ? c - '0'
                              : c >= 'a' && c <= 'f' ? c - 'a' + 10
                              : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                     : -1;
            if (digit < 0)
                return ContentError("color must be #RRGGBB");
            rgb = rgb * 16 + unsigned(digit);
        }
    }
    if (!position && !offset && !rotation && !scale && !stretch && !color)
        return ContentError("No edit was supplied");
    MMActorTransformRequest request{};
    request.relative = args.Get("relative") && args.Get("relative")->AsBool();
    if (position || offset)
    {
        if (position)
        {
            const auto origin = mm_body_origin(&mm_body_owner_state(actor->Pbody())->shape);
            delta[0] = pos[0] - BrScalarToFloat(origin.dxr);
            delta[1] = pos[1] - BrScalarToFloat(origin.dyr);
            delta[2] = pos[2] - BrScalarToFloat(origin.dzr);
        }
        request.changes |= MM_ACTOR_TRANSFORM_MOVE;
        request.delta = {BrFloatToScalar(float(delta[0])), BrFloatToScalar(float(delta[1])),
                         BrFloatToScalar(float(delta[2]))};
    }
    if (rotation)
    {
        request.changes |= MM_ACTOR_TRANSFORM_ROTATE;
        for (unsigned axis = 0; axis < 3; ++axis)
            request.angles[axis] = BR_ANGLE_DEG(std::fmod(angles[axis], 360.0));
    }
    if (scale)
    {
        request.changes |= MM_ACTOR_TRANSFORM_SCALE;
        request.scale = BrFloatToScalar(float(factor));
    }
    if (stretch)
    {
        request.changes |= MM_ACTOR_TRANSFORM_STRETCH;
        request.stretch = {BrFloatToScalar(float(pulls[0])), BrFloatToScalar(float(pulls[1])),
                           BrFloatToScalar(float(pulls[2]))};
    }
    struct Appearance
    {
        PMovie movie;
        unsigned rgb;
        bool shaded;
    } appearance{movie, rgb, !shaded || shaded->AsBool()};
    ScopedBodyCostume before;
    if (color)
    {
        if (!before.FGet(actor->Pbody()))
            return ContentError("Cannot snapshot the actor's costume");
        request.appearance_context = &appearance;
        request.apply_appearance = [](void *context, void *actor) -> int {
            const auto &value = *static_cast<Appearance *>(context);
            return AuthorColor(value.movie, static_cast<PActor>(actor), value.rgb, value.shaded);
        };
    }
    const int result = actor->Transform(request);
    if (result == MM_ACTOR_TRANSFORM_NO_SNAPSHOT)
        return ContentError("Cannot snapshot the actor");
    if (result != MM_ACTOR_TRANSFORM_APPLIED)
    {
        if (color)
            before.Set(actor->Pbody());
        return ContentError("Actor edit failed; the actor was restored");
    }
    movie->Pscen()->SelectActr(actor);
    AuthorRefresh(movie);
    return _WrapInfoAsContent(AuthorActorInfo(actor));
}

static JVal Tool_InspectActor(const JVal &args)
{
    auto movie = AuthorMovie();
    const auto id = args.Get("actor_id");
    auto actor = movie && movie->Pscen() && id && id->IsInt() && id->AsInt() >= 0 && id->AsInt() <= INT32_MAX
                     ? movie->Pscen()->PactrFromArid(long(id->AsInt()))
                     : nullptr;
    return actor ? _WrapInfoAsContent(AuthorActorInfo(actor)) : ContentError("Unknown actor_id");
}

static JVal Tool_TransformActors(const JVal &args)
{
    const auto edits = args.Get("edits");
    auto movie = AuthorMovie();
    if (!movie || !edits || !edits->IsArr() || edits->a->empty() || edits->a->size() > 256)
        return ContentError("Supply 1..256 actor edits for an idle scene");
    struct Defer
    {
        Defer()
        {
            ++authorDeferredRefresh;
        }
        ~Defer()
        {
            --authorDeferredRefresh;
        }
    };
    JVal error;
    long completed = 0;
    {
        Defer defer;
        for (const auto &edit : *edits->a)
        {
            auto result = Tool_TransformActor(edit);
            if (result.Get("isError") && result.Get("isError")->AsBool())
            {
                error = std::move(result);
                break;
            }
            ++completed;
        }
    }
    AuthorRefresh(movie);
    if (!error.IsNull())
    {
        error.Set("completed", JVal::MkInt(completed));
        return error;
    }
    JVal result = JVal::MkObj();
    result.Set("completed", JVal::MkInt(completed));
    return _WrapInfoAsContent(result);
}

static JVal Tool_ImportSound(const JVal &args)
{
    auto movie = AuthorMovie();
    const auto path = args.Get("path");
    if (!movie || !movie->Pscen() || !path || !path->IsStr() || path->AsStr().empty() || path->AsStr().size() > 240)
        return ContentError("An idle scene and a sound file path are required");
    Filename filename;
    if (!AuthorFilename(path->AsStr(), &filename))
        return ContentError("Invalid sound path");
    auto file = FileObject::PfilOpen(&filename);
    if (!file)
        return ContentError("Cannot open the sound file");
    MMResourceCache *resources = nullptr;
    MMU32 number = cnoNil;
    String name;
    name.SetSzs(PszLit("Opening dialogue"));
    const auto title = EngineSound::ImportTitle(name);
    const auto input = EngineSoundFileImport(file, &title, MM_SOUND_FILE_AUTO);
    MMMovieSoundImportRequest request{&input, stySpeech, &number, &resources};
    const bool copied = movie->WithSoundSave(mm_movie_sound_import_scoped, &request) > 0;
    ReleasePpo(&file);
    if (!copied)
        return ContentError("Cannot import the sound file");
    const MMTag tag{ksidUseCrf, resources, kctgMsnd, number};
    const MMMovieSoundPlacement cue{&tag, 0, 0, 0, 0, MM_MOVIE_SOUND_DEFAULT_VOLUME, MM_SOUND_STYLE_SPEECH};
    if (movie->WithEdit(mm_movie_edit_place_sound, &cue) <= 0)
        return ContentError("Cannot place the sound cue");
    AuthorRefresh(movie);
    return ContentText("Sound imported and placed at the current frame.");
}

static JVal Tool_SaveMovie(const JVal &args)
{
    auto movie = AuthorMovie();
    const auto path = args.Get("path");
    if (!movie || !path || !path->IsStr() || path->AsStr().empty() || path->AsStr().size() > 240)
        return ContentError("An idle movie and a full destination path are required");
    Filename file;
    if (!AuthorFilename(path->AsStr(), &file))
        return ContentError("Invalid destination path");
    if (file.TExists() != tNo)
        return ContentError("Destination exists or cannot be checked; choose a new file");
    if (!movie->FSaveToFni(&file, true))
        return ContentError("Movie save failed");
    return ContentText("Movie saved through Studio's normal file writer.");
}
