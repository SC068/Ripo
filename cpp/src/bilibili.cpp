#include "bilibili.h"
#include "clipboard_images.h"
#include "media_metadata.h"
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtCore/QTemporaryDir>
#include <QtCore/QUrlQuery>
#include <cmath>
namespace Foldera {
namespace {
QUrl endpoint(const QString &path, const QList<QPair<QString, QString>> &values = {}) {
    QUrl url("https://api.bilibili.com" + path);
    QUrlQuery q;
    for (const auto &item : values)
        q.addQueryItem(item.first, item.second);
    url.setQuery(q);
    return url;
}
QStringList addresses(const QJsonObject &stream) {
    QStringList urls;
    auto add = [&](QString value) {
        if (value.startsWith("//"))
            value.prepend("https:");
        if (biliTrustedUrl(QUrl(value), true) && !urls.contains(value))
            urls.append(value);
    };
    add(stream.value("baseUrl").toString(stream.value("base_url").toString(stream.value("url").toString())));
    for (const auto &item : stream.value("backupUrl").toArray())
        add(item.toString());
    for (const auto &item : stream.value("backup_url").toArray())
        add(item.toString());
    return urls;
}
QString safeName(QString name) {
    name.replace(QRegularExpression("[<>:\"/\\\\|?*\\x00-\\x1f]"), "_");
    name = name.left(120).trimmed();
    while (name.endsWith('.') || name.endsWith(' '))
        name.chop(1);
    if (name.isEmpty())
        name = "Bilibili";
    if (QRegularExpression("^(con|prn|aux|nul|com[1-9]|lpt[1-9])(?:\\.|$)",
                           QRegularExpression::CaseInsensitiveOption)
            .match(name)
            .hasMatch())
        name.prepend('_');
    return name;
}
} // namespace
QJsonObject BilibiliClient::api(QUrl url, const FileTask &task, bool signedQuery) {
    task.check();
    if (signedQuery) {
        if (imageKey.isEmpty()) {
            const auto nav = api(endpoint("/x/web-interface/nav"), task);
            const auto wbi = nav.value("wbi_img").toObject();
            imageKey = QFileInfo(QUrl(wbi.value("img_url").toString()).path()).completeBaseName();
            subKey = QFileInfo(QUrl(wbi.value("sub_url").toString()).path()).completeBaseName();
        }
        url = biliSignedUrl(url, imageKey, subKey, QDateTime::currentSecsSinceEpoch());
    }
    const auto response = transport(url, cookie, {}, 8 * 1024 * 1024, task);
    if (!response.redirect.isEmpty())
        throw Error(I18n::text("bili.api_error"));
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(response.body, &error);
    const auto object = doc.object();
    if (error.error != QJsonParseError::NoError || !object.contains("code"))
        throw Error(I18n::text("bili.api_error"));
    if (object.value("code").toInt() != 0 &&
        !(url.path() == "/x/web-interface/nav" && object.value("data").toObject().contains("wbi_img")))
        throw Error(I18n::text("bili.api_code").arg(object.value("code").toInt()));
    return object.value("data").toObject();
}
QJsonObject BilibiliClient::resolve(const QString &link, const FileTask &task) {
    task.progress(I18n::text("bili.resolving"));
    auto normalized = biliVideoLink(link);
    if (normalized.isEmpty())
        throw Error(I18n::text("bili.invalid_url"));
    QUrl url(normalized);
    for (int i = 0; url.host() == "b23.tv" || url.host() == "bili2233.cn"; ++i) {
        if (i >= 5)
            throw Error(I18n::text("bili.invalid_url"));
        const auto reply = transport(url, {}, {}, 2 * 1024 * 1024, task);
        normalized = biliVideoLink(reply.redirect.toString());
        if (normalized.isEmpty())
            throw Error(I18n::text("bili.invalid_url"));
        url = QUrl(normalized);
    }
    const QUrlQuery query(url);
    if (url.path().startsWith("/lists/") || url.path().startsWith("/medialist/")) {
        const bool legacy = url.path().startsWith("/medialist/");
        const QString mid = url.path().split('/', Qt::SkipEmptyParts).value(legacy ? 2 : 1);
        const auto sid = query.queryItemValue(legacy ? "business_id" : "sid");
        const bool series =
            query.queryItemValue("type") == "series" || query.queryItemValue("business") == "space_series";
        if (mid.toLongLong() <= 0 || sid.toLongLong() <= 0)
            throw Error(I18n::text("bili.invalid_url"));
        QJsonArray choices;
        QSet<QString> seen;
        QString title;
        for (int page = 1; page <= 100; ++page) {
            auto data =
                api(endpoint(series ? "/x/series/archives" : "/x/polymer/web-space/seasons_archives_list",
                             {{"mid", mid},
                              {series ? "series_id" : "season_id", sid},
                              {series ? "pn" : "page_num", QString::number(page)},
                              {series ? "ps" : "page_size", "100"},
                              {"sort_reverse", "false"},
                              {"sort", "asc"},
                              {"only_normal", "true"}}),
                    task);
            if (title.isEmpty())
                title = data.value("meta").toObject().value("name").toString();
            const auto entries = data.value("archives").toArray();
            for (const auto &item : entries) {
                const auto entry = item.toObject();
                const auto bvid = entry.value("bvid").toString();
                if (!QRegularExpression("^BV[0-9A-Za-z]{10}$").match(bvid).hasMatch())
                    throw Error(I18n::text("bili.api_error"));
                if (seen.contains(bvid))
                    throw Error(I18n::text("bili.api_error"));
                seen.insert(bvid);
                choices.append(QJsonObject{{"title", entry.value("title")},
                                           {"link", "https://www.bilibili.com/video/" + bvid + "?p=1"}});
            }
            const auto total = data.value("page").toObject().value("total").toInt(
                data.value("page").toObject().value("count").toInt());
            if (total > 0) {
                if (choices.size() >= total)
                    return {{"title", title}, {"choices", choices}};
                if (entries.isEmpty())
                    throw Error(I18n::text("bili.api_error"));
            } else {
                const auto effective = data.value("page").toObject().value("size").toInt(100);
                if (entries.isEmpty() || entries.size() < qMax(1, effective))
                    return {{"title", title}, {"choices", choices}};
            }
        }
        throw Error(I18n::text("bili.response_limit"));
    }
    const auto id = url.path().split('/', Qt::SkipEmptyParts).value(1);
    const bool bv = id.startsWith("BV", Qt::CaseInsensitive);
    const auto data =
        api(endpoint("/x/web-interface/view", {{bv ? "bvid" : "aid", bv ? id : id.mid(2)}}), task);
    if (data.value("is_upower_preview").toBool() || data.value("is_upower_preview").toInt() != 0)
        throw Error(I18n::text("bili.restricted"));
    const auto pages = data.value("pages").toArray();
    if (pages.isEmpty())
        throw Error(I18n::text("bili.unavailable"));
    const auto bvid = data.value("bvid").toString();
    if (!QRegularExpression("^BV[0-9A-Za-z]{10}$").match(bvid).hasMatch())
        throw Error(I18n::text("bili.api_error"));
    if (pages.size() > 1 && !query.hasQueryItem("p")) {
        QJsonArray choices;
        for (const auto &p : pages) {
            const auto v = p.toObject();
            choices.append(QJsonObject{
                {"title", QString("P%1 · %2").arg(v.value("page").toInt()).arg(v.value("part").toString())},
                {"link", "https://www.bilibili.com/video/" + bvid +
                             "?p=" + QString::number(v.value("page").toInt())}});
        }
        return {{"title", data.value("title")}, {"choices", choices}};
    }
    const int selected = query.hasQueryItem("p") ? query.queryItemValue("p").toInt() : 1;
    QJsonObject part;
    for (const auto &p : pages)
        if (p.toObject().value("page").toInt() == selected)
            part = p.toObject();
    if (part.isEmpty())
        throw Error(I18n::text("bili.part_missing"));
    return {{"bvid", bvid},
            {"aid", data.value("aid")},
            {"cid", part.value("cid")},
            {"title", data.value("title")},
            {"part", pages.size() > 1 ? part.value("part") : QJsonValue("")},
            {"cover", data.value("pic").toString().isEmpty()?part.value("first_frame"):data.value("pic")},
            {"page", selected},
            {"link", "https://www.bilibili.com/video/" + bvid + "?p=" + QString::number(selected)}};
}
QJsonObject BilibiliClient::selectStreams(const QJsonObject &data) {
    if (data.value("is_preview").toInt() != 0 || data.value("is_preview").toBool() ||
        data.value("drm_tech_type").toInt() != 0)
        throw Error(I18n::text("bili.restricted"));
    const auto dash = data.value("dash").toObject();
    QJsonObject video, audio;
    for (const auto &v : dash.value("video").toArray()) {
        const auto s = v.toObject();
        if (s.value("drm_tech_type").toInt() != 0 || addresses(s).isEmpty())
            continue;
        const int quality = s.value("id").toInt(), best = video.value("id").toInt();
        const bool avc = s.value("codecs").toString().startsWith("avc");
        const bool bestAvc = video.value("codecs").toString().startsWith("avc");
        if (video.isEmpty() || quality > best || (quality == best && avc && !bestAvc) ||
            (quality == best && avc == bestAvc &&
             s.value("bandwidth").toDouble() > video.value("bandwidth").toDouble()))
            video = s;
    }
    for (const auto &a : dash.value("audio").toArray()) {
        const auto s = a.toObject();
        if (!s.value("codecs").toString().startsWith("mp4a") || addresses(s).isEmpty())
            continue;
        if (audio.isEmpty() || s.value("bandwidth").toDouble() > audio.value("bandwidth").toDouble())
            audio = s;
    }
    if (!video.isEmpty()) {
        if (audio.isEmpty())
            throw Error(I18n::text("bili.unavailable"));
        return {{"video", video}, {"audio", audio}};
    }
    const auto durl = data.value("durl").toArray();
    if (durl.size() == 1 && !addresses(durl.first().toObject()).isEmpty())
        return {{"progressive", durl.first()}};
    throw Error(I18n::text("bili.unavailable"));
}
QJsonObject BilibiliClient::streams(const QJsonObject &video, const FileTask &task) {
    auto data =
        api(endpoint("/x/player/wbi/playurl", {{"bvid", video.value("bvid").toString()},
                                               {"cid", QString::number(video.value("cid").toInteger())},
                                               {"qn", "127"},
                                               {"fnver", "0"},
                                               {"fnval", "4048"},
                                               {"fourk", "1"}}),
            task, true);
    return selectStreams(data);
}
QJsonArray BilibiliClient::subtitles(const QJsonObject &video, const FileTask &task) {
    return api(endpoint("/x/player/wbi/v2", {{"aid", QString::number(video.value("aid").toInteger())},
                                             {"cid", QString::number(video.value("cid").toInteger())}}),
               task, true)
        .value("subtitle")
        .toObject()
        .value("subtitles")
        .toArray();
}
QString biliSrt(const QJsonArray &body) {
    QString text;
    int number = 0;
    auto stamp = [](double value) {
        const qint64 ms = qRound64(value * 1000);
        return QString("%1:%2:%3,%4")
            .arg(ms / 3600000, 2, 10, QChar('0'))
            .arg(ms / 60000 % 60, 2, 10, QChar('0'))
            .arg(ms / 1000 % 60, 2, 10, QChar('0'))
            .arg(ms % 1000, 3, 10, QChar('0'));
    };
    for (const auto &item : body) {
        const auto row = item.toObject();
        const auto from = row.value("from").toDouble(-1), to = row.value("to").toDouble(-1);
        if (!std::isfinite(from) || !std::isfinite(to) || from < 0 || to <= from || to > 604800)
            throw Error(I18n::text("bili.subtitle_error"));
        auto content = row.value("content").toString();
        content.replace('\r', "");
        content.replace(QChar(0), QChar(' '));
        content.replace(QRegularExpression("\\n[ \\t]*\\n"), "\n");
        content = content.toHtmlEscaped().trimmed();
        if (content.isEmpty())
            continue;
        text +=
            QString::number(++number) + '\n' + stamp(from) + " --> " + stamp(to) + '\n' + content + "\n\n";
    }
    return text;
}
QJsonObject BilibiliClient::download(Catalog &catalog, const QString &link, qint64 root,
                                     const QString &folder, const FileTask &task) {
    validateLogicalPath(folder.isEmpty() ? "_" : folder);
    QString base;
    for (const auto &r : catalog.roots())
        if (r.value("id").toInteger() == root)
            base = r.value("path").toString();
    const bool owned = catalog.managed(root);
    auto checkTarget = [&] {
        task.check();
        if (base.isEmpty())
            throw Error(I18n::text("bili.target_missing"));
        if (owned)
            catalog.verifyOwned(root, base);
        const auto current = catalog.query("SELECT path FROM roots WHERE id=?", {root});
        if (current.isEmpty() || canonical(current.first().value("path").toString()) != canonical(base))
            throw Error(I18n::text("bili.target_missing"));
        if (!folder.isEmpty() && !catalog.folderPaths(root).contains(folder))
            throw Error(I18n::text("bili.target_missing"));
        if (!owned &&
            (!within(QDir(base).filePath(folder), base) || !QFileInfo(QDir(base).filePath(folder)).isDir()))
            throw Error(I18n::text("bili.target_missing"));
    };
    checkTarget();
    const auto ffmpeg = biliFfmpeg();
    auto video = resolve(link, task);
    if (video.contains("choices"))
        throw Error(I18n::text("bili.choose"));
    QTemporaryDir temp;
    if (!temp.isValid())
        throw Error(I18n::text("bili.disk_error"));
    auto transfer = [&](const QJsonObject &stream, const QString &destination) {
        const auto candidates = addresses(stream);
        for (int i = 0; i < candidates.size(); ++i) {
            try {
                QUrl url(candidates[i]);
                for (int redirects = 0; redirects < 5; ++redirects) {
                    if (!biliTrustedUrl(url, true))
                        throw Error(I18n::text("bili.invalid_url"));
                    auto response = transport(url, {}, destination, 100LL * 1024 * 1024 * 1024, task);
                    if (response.redirect.isEmpty())
                        return;
                    url = response.redirect;
                }
                throw Error(I18n::text("bili.invalid_url"));
            } catch (...) {
                task.check();
                if (i == candidates.size() - 1)
                    throw;
            }
        }
        throw Error(I18n::text("bili.unavailable"));
    };
    QJsonObject selected;
    for (int attempt = 0; attempt < 3; ++attempt) {
        try {
            selected = streams(video, task);
            task.phase(1);
            task.progress(I18n::text("bili.video_transfer"));
            if (selected.contains("progressive"))
                transfer(selected.value("progressive").toObject(), temp.filePath("video.m4s"));
            else {
                transfer(selected.value("video").toObject(), temp.filePath("video.m4s"));
                task.phase(2);
                task.progress(I18n::text("bili.audio_transfer"));
                transfer(selected.value("audio").toObject(), temp.filePath("audio.m4s"));
            }
            break;
        } catch (...) {
            task.check();
            if (attempt == 2)
                throw;
        }
    }
    task.phase(3);
    task.progress(I18n::text("bili.subtitle_transfer"));
    const auto tracks = subtitles(video, task);
    QStringList args{"-nostdin",  "-hide_banner", "-loglevel",
                     "error",     "-y",           "-protocol_whitelist",
                     "file,pipe", "-i",           temp.filePath("video.m4s")};
    const bool separate = selected.contains("audio");
    if (separate)
        args << "-protocol_whitelist" << "file,pipe" << "-i" << temp.filePath("audio.m4s");
    int inputs = separate ? 2 : 1;
    QJsonArray savedTracks;
    if (tracks.size() > 64)
        throw Error(I18n::text("bili.response_limit"));
    for (const auto &t : tracks) {
        const auto track = t.toObject();
        auto address = track.value("subtitle_url").toString();
        if (address.startsWith("//"))
            address.prepend("https:");
        if (!biliTrustedUrl(QUrl(address), true))
            throw Error(I18n::text("bili.subtitle_error"));
        const auto reply = transport(QUrl(address), {}, {}, 8 * 1024 * 1024, task);
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(reply.body, &error);
        if (!reply.redirect.isEmpty() || error.error != QJsonParseError::NoError ||
            !document.object().value("body").isArray())
            throw Error(I18n::text("bili.subtitle_error"));
        const auto srt = biliSrt(document.object().value("body").toArray());
        if (srt.isEmpty())
            continue;
        const auto name = temp.filePath(QString("subtitle%1.srt").arg(savedTracks.size()));
        QFile file(name);
        const auto bytes = srt.toUtf8();
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
            throw Error(I18n::text("bili.disk_error"));
        file.close();
        args << "-protocol_whitelist" << "file,pipe" << "-i" << name;
        savedTracks.append(track);
    }
    args << "-map" << "0:v:0" << "-map" << (separate ? "1:a:0" : "0:a:0");
    for (int i = 0; i < savedTracks.size(); ++i) {
        args << "-map" << QString::number(inputs + i) + ":s:0";
        auto track = savedTracks[i].toObject();
        const auto language = track.value("lan").toString();
        const QMap<QString, QString> languages{
            {"zh-CN", "zho"}, {"zh-Hans", "zho"}, {"ai-zh", "zho"}, {"zh-TW", "zho"}, {"zh-Hant", "zho"},
            {"en", "eng"},    {"ai-en", "eng"},   {"ja", "jpn"},    {"ko", "kor"},    {"fr", "fra"},
            {"de", "deu"},    {"es", "spa"},      {"ru", "rus"}};
        args << QString("-metadata:s:s:%1").arg(i) << "language=" + languages.value(language, "und")
             << QString("-metadata:s:s:%1").arg(i) << "title=" + track.value("lan_doc").toString();
    }
    const auto output = temp.filePath("output.mp4");
    args << "-c:v" << "copy" << "-c:a" << "copy" << "-c:s" << "mov_text"
         << "-map_metadata" << "-1" << "-map_chapters" << "-1" << "-movflags"
         << "+faststart" << output;
    task.phase(4);
    task.progress(I18n::text("bili.muxing"));
    QProcess process;
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments *p) { p->flags |= 0x08000000; });
#endif
    process.setProcessChannelMode(QProcess::SeparateChannels);
    process.start(ffmpeg, args);
    if (!process.waitForStarted(10000))
        throw Error(I18n::text("bili.mux_error"));
    while (!process.waitForFinished(100)) {
        process.readAllStandardError();
        if (task.cancelled()) {
            process.kill();
            process.waitForFinished(3000);
            task.check();
        }
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0 ||
        QFileInfo(output).size() == 0)
        throw Error(I18n::text("bili.mux_error"));
    // A failed optional cover must never discard a successfully downloaded video.
    const auto coverFile=temp.filePath("cover.image");bool hasCover=false;
    try {
        QUrl url(video.value("cover").toString());
        if(url.scheme()=="http")url.setScheme("https");
        for(int redirects=0;redirects<5&&biliTrustedUrl(url,true);++redirects) {
            auto quiet=task;quiet.transfer=[](qint64,qint64){};
            const auto response=transport(url,{},coverFile,16LL*1024*1024,quiet);
            if(response.redirect.isEmpty()){hasCover=true;break;}url=response.redirect;
        }
    }catch(const std::exception&){task.check();}
    checkTarget();
    auto stem = safeName(
        video.value("title").toString() +
        (video.value("part").toString().isEmpty()
             ? QString()
             : " - P" + QString::number(video.value("page").toInt()) + " " + video.value("part").toString()));
    QString name = stem + ".mp4";
    auto logical = [&] { return (folder.isEmpty() ? QString() : folder + '/') + name; };
    int suffix = 2;
    while (
        !catalog.query("SELECT 1 FROM assets WHERE root_id=? AND rel_path=?", {root, logical()}).isEmpty() ||
        (!owned && QFileInfo::exists(QDir(base).filePath(logical()))))
        name = stem + QString(" (%1).mp4").arg(suffix++);
    QJsonObject row;
    QString mapped;
    if (owned)
        row = catalog.ownFile(root, output, logical(), video.value("link").toString());
    else {
        mapped = QDir(base).filePath(logical());
        if (!QFile::copy(output, mapped))
            throw Error(I18n::text("bili.disk_error"));
        try {
            row = ClipboardImages::indexExisting(catalog, mapped, base, root, video.value("link").toString(),
                                                 {}, logical());
        } catch (...) {
            QFile::remove(mapped);
            throw;
        }
    }
    if(hasCover) {try {saveVideoCover(catalog,row,coverFile);}catch(const std::exception&) {}}
    return {{"owned", owned},
            {"count", 1},
            {"root_id", root},
            {"files", QJsonArray{QJsonObject{{"id", row.value("id")},
                                             {"path", catalog.pathFor(row)},
                                             {"size", row.value("size")},
                                             {"mtime_ns", row.value("mtime_ns")}}}},
            {"errors", QJsonArray()},
            {"directories", QJsonArray()}};
}
} // namespace Foldera
