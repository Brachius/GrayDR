#include "xmlparserthread.h"

#include <QXmlStreamReader>

#include "gamedatacontainer.h"
#include "textutils.h"
#include "../../engine/traveldebug.h"

XmlParserThread::XmlParserThread(QObject *parent, GameDataContainer* dataContainer) : Parent(parent), gameDataContainer(dataContainer) {
    rxDmg.setPattern("\\bat you\\..*\\blands\\b");
    
    bold = false;
    initCastTime = false;
    prompt = false;

    charName = "";

    mono = false;

    pushStream = false;
}

void XmlParserThread::addData(QByteArray buffer) {
    GrayEngine::IngressBatch batch;
    batch.append(std::move(buffer), 0);
    addDataWithProvenance(std::move(batch));
}

void XmlParserThread::addDataWithProvenance(GrayEngine::IngressBatch batch) {
    Parent::addData(batch);
}

void XmlParserThread::processReplayData(const QByteArray& data) {
    onProcess(data);
}

void XmlParserThread::processReplayData(const GrayEngine::IngressBatch& data) {
    onProcess(data);
}

QString XmlParserThread::fixInputXml(QString data) {
    data.replace(QRegularExpression("&(?!#?[a-z0-9]+;)"), "&amp;");

    // pushStream
    data.replace(QRegularExpression("<pushStream(.+?)\\/>"), "<!---->\r\n<pushStream\\1>");
    data.replace(QRegularExpression("<popStream[^>]*\\/>"), "</pushStream>\r\n<!---->");

    return data;
}

void XmlParserThread::flushStream() {
    pushStream = false;
    if(!streamCache.isEmpty()) {
        currentIngressSequence = ingressForRange(
            streamCacheIngress, 0, streamCache.size());
        TextUtils::plainToHtml(streamCache);
        publishText("Error: Unable to parse - " +
                    streamCache.toLocal8Bit(), false);
    }
    streamCache.clear();
    streamCacheIngress.clear();
}

/* cache streams */
void XmlParserThread::onProcess(const QByteArray& data) {
    GrayEngine::IngressBatch batch;
    batch.append(data, 0);
    onProcess(batch);
}

void XmlParserThread::appendStreamChunk(const QString& data, qint64 sequence) {
    if (data.isEmpty()) return;
    streamCache.append(data);
    if (!streamCacheIngress.isEmpty()
            && streamCacheIngress.last().sequence == sequence) {
        streamCacheIngress.last().length += data.size();
    } else {
        IngressSpan span;
        span.length = data.size();
        span.sequence = sequence;
        streamCacheIngress.append(span);
    }
}

// Insert synthetic text into the cache and grow the provenance span that
// covers the insertion point, so later offsets still map to the right
// ingress sequence.
void XmlParserThread::insertIntoStreamCache(int position,
                                            const QString& text) {
    streamCache.insert(position, text);
    int offset = 0;
    for (IngressSpan& span : streamCacheIngress) {
        if (position <= offset + span.length) {
            span.length += text.size();
            return;
        }
        offset += span.length;
    }
    if (!streamCacheIngress.isEmpty())
        streamCacheIngress.last().length += text.size();
}

// A prompt ends an open stream (live 2026-09-08, Braxa, Wyvern Mountain).
// The game sent `<popStream/><pushStream id="combat"/><prompt/>` with no
// pop after that push, then plain lines, then two whole room blocks in
// the next chunks. The cache-until-pop rule below held ALL of it for 600
// ms until an unrelated combat pop arrived, then parsed everything as one
// combat stream: the story window printed the rooms jumbled and late, no
// <nav>/<compass> events fired, the room number never advanced, and the
// travel session timed out and re-planned from two rooms back ("southwest"
// x8 into "You can't go there"). Lich never holds: its stream parser fires
// every tag event regardless of the current stream, so its room counter
// ticked and go2 walked on. Stream text never spans a prompt in DR output,
// so closing an open push at the next complete <prompt> gives the same
// result: the push's own text still routes to its window, everything
// after the prompt is ordinary game data. Legitimate multi-chunk streams
// (an inventory list split by the network) carry no prompt until their pop
// and keep the hold.
void XmlParserThread::closeOpenStreamsAtPrompt() {
    static const QRegularExpression pushOpen("<pushStream\\b[^>]*\\/>");
    static const QRegularExpression popOpen("<popStream\\b[^>]*\\/>");
    static const QRegularExpression promptOpen("<prompt\\b[^>]*>");
    int from = 0;
    while (true) {
        const QRegularExpressionMatch push = pushOpen.match(streamCache, from);
        if (!push.hasMatch()) return;
        const int pushEnd = push.capturedEnd();
        const int pop = streamCache.indexOf(popOpen, pushEnd);
        const int prompt = streamCache.indexOf(promptOpen, pushEnd);
        if (prompt != -1 && (pop == -1 || prompt < pop)) {
            GrayEngine::TravelDebug::log("parser",
                QStringLiteral("prompt inside an open stream -> synthetic "
                               "popStream before it"));
            insertIntoStreamCache(prompt, QStringLiteral("<popStream/>"));
        }
        from = pushEnd;
    }
}

QVector<XmlParserThread::IngressSpan>
XmlParserThread::takeStreamPrefix(int length) {
    QVector<IngressSpan> prefix;
    int remaining = qMax(0, length);
    while (remaining > 0 && !streamCacheIngress.isEmpty()) {
        IngressSpan& first = streamCacheIngress.first();
        const int taken = qMin(remaining, first.length);
        IngressSpan part;
        part.length = taken;
        part.sequence = first.sequence;
        prefix.append(part);
        first.length -= taken;
        remaining -= taken;
        if (first.length == 0) streamCacheIngress.removeFirst();
    }
    return prefix;
}

qint64 XmlParserThread::ingressForRange(const QVector<IngressSpan>& spans,
                                        int start, int length) {
    const int end = start + qMax(1, length);
    int offset = 0;
    qint64 earliest = 0;
    for (const IngressSpan& span : spans) {
        const int spanEnd = offset + span.length;
        if (spanEnd > start && offset < end) {
            // Sequence zero denotes intentionally unknown provenance. Do not
            // convert legacy/replay input into falsely stale evidence.
            if (span.sequence <= 0) return 0;
            earliest = earliest == 0 ? span.sequence
                                     : qMin(earliest, span.sequence);
        }
        offset = spanEnd;
        if (offset >= end) break;
    }
    return earliest;
}

void XmlParserThread::requestFlushStream() {
    GrayEngine::IngressBatch batch;
    batch.flushRequest = true;
    Parent::addData(std::move(batch));
}

void XmlParserThread::onProcess(const GrayEngine::IngressBatch& data) {
    if (data.flushRequest) {
        flushStream();
        return;
    }
    emit ingressBatchStarted();
    struct BatchFinish {
        XmlParserThread* parser;
        ~BatchFinish() {
            emit parser->ingressBatchFinished();
        }
    } finish{this};
    for (const GrayEngine::IngressChunk& chunk : data.chunks)
        appendStreamChunk(QString::fromLocal8Bit(chunk.data), chunk.sequence);
    closeOpenStreamsAtPrompt();

    const QRegularExpression completePush("<pushStream\\b[^>]*\\/?>");
    const QRegularExpression completePop("<popStream\\b[^>]*\\/?>");
    const int lastPush = streamCache.lastIndexOf(completePush);
    const int lastPop = streamCache.lastIndexOf(completePop);

    if(lastPush != -1 && lastPop < lastPush) {
        pushStream = true;
        return;
    }
    if(pushStream && lastPop == -1) {
        return;
    }
    pushStream = false;

    const QRegularExpression completePromptOpen("<prompt\\b[^>]*>");
    const int lastPromptOpen = streamCache.lastIndexOf(completePromptOpen);
    const int lastPromptClose = streamCache.lastIndexOf("</prompt>");
    if(lastPromptOpen != -1 && lastPromptClose < lastPromptOpen) {
        return;
    }

    const QStringList pairedTags = {
        QStringLiteral("a"), QStringLiteral("app"), QStringLiteral("b"),
        QStringLiteral("compass"), QStringLiteral("component"), QStringLiteral("d"),
        QStringLiteral("dialogData"), QStringLiteral("dynaStream"), QStringLiteral("inv"),
        QStringLiteral("left"), QStringLiteral("nav"), QStringLiteral("preset"),
        QStringLiteral("right"), QStringLiteral("spell")
    };
    for(const QString& tag : pairedTags) {
        const QRegularExpression completeOpen(
                QStringLiteral("<%1\\b(?![^>]*\\/>)[^>]*>").arg(tag));
        const int lastOpen = streamCache.lastIndexOf(completeOpen);
        const int lastClose = streamCache.lastIndexOf(
                QStringLiteral("</%1>").arg(tag));
        if(lastOpen != -1 && lastClose < lastOpen) {
            return;
        }
    }

    const int lastContainerClear = streamCache.lastIndexOf(
            QRegularExpression(QStringLiteral("<clearContainer\\b[^>]*/>")));
    if(lastContainerClear != -1 &&
       streamCache.indexOf(QStringLiteral("\r\n"), lastContainerClear) == -1) {
        return;
    }

    const int partialTagStart = streamCache.lastIndexOf('<');
    const int lastTagEnd = streamCache.lastIndexOf('>');
    if(partialTagStart > lastTagEnd) {
        const QString completePrefix = streamCache.left(partialTagStart);
        streamCache = streamCache.mid(partialTagStart);
        const QVector<IngressSpan> prefixIngress =
            takeStreamPrefix(partialTagStart);
        if(!completePrefix.isEmpty()) {
            this->process(completePrefix, prefixIngress);
        }
        return;
    }

    const QVector<IngressSpan> ingress = takeStreamPrefix(streamCache.size());
    this->process(streamCache, ingress);
    streamCache.clear();
}

void XmlParserThread::process(QString data,
                              const QVector<IngressSpan>& ingress) {
    data = TextUtils::rstrip(data);
    const QStringList sourceLines = data.split(QStringLiteral("\r\n"));
    QList<QString> lines;
    QVector<qint64> lineIngress;
    int sourceOffset = 0;
    for (const QString& sourceLine : sourceLines) {
        const int sourceExtent = qMin(sourceLine.size() + 2,
                                      data.size() - sourceOffset);
        const qint64 sourceIngress = ingressForRange(
            ingress, sourceOffset, sourceExtent);
        const QStringList fixedLines = fixInputXml(sourceLine).split(
            QStringLiteral("\r\n"));
        for (const QString& fixedLine : fixedLines) {
            lines.append(fixedLine);
            lineIngress.append(sourceIngress);
        }
        sourceOffset += sourceLine.size() + 2;
    }

    for(int i = 0; i < lines.size(); i++) {
        const int firstLine = i;
        // The travel journal now lives in the debug log, which already
        // records every inbound packet; mirroring each XML line into it
        // again (the old file-sink habit) would double the log.
        if(lines.at(i).contains(QRegularExpression("^<output.*mono.*>"))) {
            mono = true;
        } else if(lines.at(i).contains(QRegularExpression("^<output.*>"))) {
            mono = false;
        }

        if(lines.at(i).startsWith("<pushStream")) {
            const QString xml = aggregateXml("pushStream", lines, i);
            currentIngressSequence = 0;
            for (int index = firstLine; index <= i; ++index) {
                const qint64 sequence = lineIngress.value(index);
                if (sequence <= 0) { currentIngressSequence = 0; break; }
                currentIngressSequence = currentIngressSequence == 0
                    ? sequence : qMin(currentIngressSequence, sequence);
            }
            processPushStream(xml);
        } else if(lines.at(i).startsWith("<dynaStream")) {
            const QString xml = aggregateXml("dynaStream", lines, i);
            currentIngressSequence = 0;
            for (int index = firstLine; index <= i; ++index) {
                const qint64 sequence = lineIngress.value(index);
                if (sequence <= 0) { currentIngressSequence = 0; break; }
                currentIngressSequence = currentIngressSequence == 0
                    ? sequence : qMin(currentIngressSequence, sequence);
            }
            processDynaStream(xml);
        } else if(lines.at(i).startsWith("<component")) {
            const QString xml = aggregateXml("component", lines, i);
            currentIngressSequence = 0;
            for (int index = firstLine; index <= i; ++index) {
                const qint64 sequence = lineIngress.value(index);
                if (sequence <= 0) { currentIngressSequence = 0; break; }
                currentIngressSequence = currentIngressSequence == 0
                    ? sequence : qMin(currentIngressSequence, sequence);
            }
            processGameData(xml);
        } else {
            currentIngressSequence = lineIngress.value(i);
            processGameData(lines.at(i));
        }
    }
}

QString XmlParserThread::aggregateXml(QString tag, QList<QString> lines, int &i) {
    int count = 0;
    QString xml = lines.at(i) + "\n";
    while(i < lines.size() - 1) {
        count += lines.at(i).count("<" + tag) - lines.at(i).count("</" + tag + ">");
        if(count <= 0) break;
        xml += lines.at(++i) + "\n";
    }       
    return xml;
}

QString XmlParserThread::processMonoOutput(QString line) {
    if(mono) {
        line.replace("preset id=\"thought\"", "preset id=\"penalty\"");
        line.replace("preset id=\"speech\"", "preset id=\"bonus\"");        
        line.replace(QRegularExpression("(?<=>|^)(\\s{1,})(?=<)"), "<![CDATA[\\1]]>"); // preserve whitespaces in mono output
    }
    return line;
}

void XmlParserThread::processGameData(QString data) {
    data = processMonoOutput(data);
    data = fixCmdUnescapedTags(data);

    QDomDocument doc("gameData");
    if(!doc.setContent(this->wrapRoot(data))) {                
        // never logged into stormfront; send default settings
        if(data.contains("space not found")) {
            emit writeDefaultSettings(stormfrontSettings);
            return;
        }
        TextUtils::plainToHtml(data);
        if(!doc.setContent(this->wrapRoot(this->wrapCdata(data)))) {
            this->warnInvalidXml("game-data-doc", data);
            return;
        }
    }

    QDomElement root = doc.documentElement();
    QDomNode n = root.firstChild();

    gameText = "";
    bool empty = false;
    creatureBoundarySeen = false;
    while(!n.isNull()) {
        // plain text
        if(!filterPlainText(root, n)) {
            empty = false;
            break;
        }
        // data tags
        empty = filterDataTags(root, n);

        n = n.nextSibling();
    }
    // Publish only after the prompt/component update boundary. Network chunks
    // can split consecutive statuses (including inside a tag), so publishing
    // from each process call would temporarily replace the roster with halves.
    if(creatureBoundarySeen && pendingCreatureSnapshot) {
        emit updateCreatures(pendingCreatures);
        pendingCreatures.clear();
        pendingCreatureSnapshot = false;
    }
    if(!empty) publishText(gameText.toLocal8Bit(), prompt);
}

bool XmlParserThread::filterPlainText(QDomElement root, QDomNode n) {
    QDomElement e = n.toElement();

    /* Process game text with start tag only */        
    if(e.tagName() == "mode") {
        if(e.attribute("id") == "GAME") {
            emit gameModeIsCmgr(false);
            stormfrontSettings = toString(n.nextSiblingElement()).trimmed();
        } else if(e.attribute("id") == "CMGR") {
            emit gameModeIsCmgr(true);
            gameDataContainer->setRoomDesc("");
            publishRoomUpdate();
        } else {
            emit gameModeIsCmgr(false);
        }
    } if(e.tagName() == "settingsInfo") {
        emit writeModeSettings();
        emit writeSettings();
    } if(e.tagName() == "app") {
        this->charName = e.attribute("char");
        gameDataContainer->setCharName(charName);
        emit setMainTitle(" - " + this->charName);
    } else if(e.tagName() == "style" && e.attribute("id") == "roomName") {
        QString roomName = root.text().trimmed();
        TextUtils::plainToHtml(roomName);
        gameText += "<span class=\"room-name\">" + roomName + "</span>";
        return false;
    /* All plain text without tags */
    } else if(n.isText()) {
        // compensate for qdomnode discarding &lt
        QString textData = n.toText().data();
        QRegularExpressionMatch roomNumberMatch =
                QRegularExpression("Room Number:\\s*(\\d+)").match(textData);
        if(roomNumberMatch.hasMatch()) {
            gameDataContainer->setRoomNumber(roomNumberMatch.captured(1));
            publishRoomUpdate();
        }
        if(!mono) TextUtils::plainToHtml(textData);
        if(bold) {
            gameText += "<span class=\"bold\">" + textData + "</span>";
        } else {
            gameText += textData;
        }
    /* Process game text between tags */
    } else if(e.tagName() == "d") {
        QString d = e.text().trimmed();
        TextUtils::plainToHtml(d);
        // Keep the link's command (it carries the item's exist id, e.g.
        // "get #123") as a span attribute: display ignores it, but the
        // engine's response journal needs it for item identification.
        const QString command = e.attribute("cmd").toHtmlEscaped();
        gameText += command.isEmpty()
            ? "<span class=\"link\">" + d + "</span>"
            : "<span class=\"link\" cmd=\"" + command + "\">" + d + "</span>";
    } else if(e.tagName() == "preset" && e.attribute("id") == "roomDesc") {
        QString preset = e.text().trimmed();
        TextUtils::plainToHtml(preset);
        gameText += preset;
    } else if(e.tagName() == "preset" && e.attribute("id") == "thought") {
        gameText += this->parseTalk(e);
    } else if(e.tagName() == "preset" && e.attribute("id") == "speech") {
        gameText += this->parseTalk(e);
    } else if(e.tagName() == "preset" && e.attribute("id") == "whisper") {
        gameText += this->parseTalk(e);
    } else if(e.tagName() == "preset" && e.attribute("id") == "penalty") {
        gameText += tr("<span class=\"penalty\">%1</span>").arg(e.text());
    } else if(e.tagName() == "preset" && e.attribute("id") == "bonus") {
        gameText += tr("<span class=\"bonus\">%1</span>").arg(e.text());
    } else if(e.tagName() == "b") {
        gameText += this->parseTalk(e);
    }
    return true;
}

bool XmlParserThread::filterDataTags(QDomElement root, QDomNode n) {
    QDomElement e = n.toElement();

    prompt = false;

    if(!e.isNull()) {
        if(e.tagName() == "prompt") {
            /* filter prompt */
            bool serverTimeValid = false;
            const qint64 serverTime =
                e.attribute("time").toLongLong(&serverTimeValid);
            if(serverTimeValid && serverTime > 0) {
                emit serverTimeObserved(serverTime);
                emit serverTimeObservedWithProvenance(serverTime,
                                                      currentIngressSequence);
            }

            if(initCastTime && serverTimeValid && serverTime > 0) {
                time.setTime_t(static_cast<uint>(serverTime));

                int t_to = time.msecsTo(castTime);
                emit setCastTimer(t_to > 300000 ? 300000 : t_to);

                initCastTime = false;
            }
            prompt = true;
            creatureBoundarySeen = true;
            // A room that sent no compass is still published, at the prompt
            // that ends its packet - never held for good.
            if(roomPublishDeferred) {
                roomPublishDeferred = false;
                publishRoomUpdate();
            }
            gameText += root.text().trimmed().toUtf8();
            this->runScheduledEvents();
        } else if(e.tagName() == "compass") {
            // Completed-room-push counter, replicated exactly from
            // Lich's parser (xmlparser.rb lines 1242-1251): a <nav/>
            // arms the sequence and the following <compass> marks the
            // room push complete. This is the ONLY signal that frees a
            // burst-walking slot — never the room number, never the
            // movement echo (user-verified against Lich 2026-08-14).
            if(navSeenForRoomPush) {
                navSeenForRoomPush = false;
                secondCompassPending = true;
            }
            if(secondCompassPending) {
                secondCompassPending = false;
                // The whole room is in: publish it before the push.
                if(roomPublishDeferred) {
                    roomPublishDeferred = false;
                    publishRoomUpdate();
                }
                GrayEngine::TravelDebug::log("parser",
                    QStringLiteral("compass after nav -> roomPushCompleted "
                                   "room=%1")
                        .arg(roomPushId));
                emit roomPushCompleted(roomPushId);
                emit roomPushCompletedWithProvenance(roomPushId,
                                                     currentIngressSequence);
            } else {
                GrayEngine::TravelDebug::log("parser",
                    QStringLiteral("compass (not armed by nav)"));
            }
            /* filter compass */
            QList<QString> directions;
            QDomNode compassNode  = root.firstChildElement("compass").firstChild();
            while(!compassNode.isNull()) {
                directions << compassNode.toElement().attribute("value");
                compassNode = compassNode.nextSibling();
            }
            qSort(directions);

            gameDataContainer->setCompassDirections(directions);

            emit updateNavigationDisplay(directions);
            emit updateMapWindow(gameDataContainer->getNodeHash());
        } else if (e.tagName() == "clearContainer") {
            QStringList container;
            QDomElement invElem = root.firstChildElement("inv");
            while(!invElem.isNull()) {
                container << invElem.text().trimmed();
                invElem = invElem.nextSiblingElement("inv");
            }
            gameDataContainer->setContainer(container);
            emit updateContainer(container);
        } else if(e.tagName() == "roundTime") {
            bool endpointValid = false;
            const qint64 endpoint =
                e.attribute("value").toLongLong(&endpointValid);
            GrayEngine::TravelDebug::log("probe", QStringLiteral(
                "parser-roundtime tag=%1 valid=%2 packet=%3")
                .arg(endpoint).arg(endpointValid).arg(currentIngressSequence));
            if(endpointValid && endpoint > 0) {
                emit roundtimeEndpointChanged(endpoint);
                emit roundtimeEndpointChangedWithProvenance(
                    endpoint, currentIngressSequence);
            }
        } else if(e.tagName() == "castTime") {
            castTime.setTime_t(e.attribute("value").toInt());
            initCastTime = true;
            // Engine countdown lands NOW, ahead of the answer line that
            // follows the tag in the same packet (a script matching that
            // line must already see the prep countdown; Lich's shape).
            bool endpointValid = false;
            const qint64 endpoint =
                e.attribute("value").toLongLong(&endpointValid);
            if(endpointValid && endpoint > 0)
                emit castTimeEndpointChanged(endpoint);
        } else if(e.tagName() == "openDialog") {
            QString id = e.attribute("id");
            if(!id.startsWith("quick") && !id.startsWith("mini")) {
                QString title = root.firstChildElement("openDialog").attribute("title");
                gameText += title + "\n";
            }
        } else if(e.tagName() == "dialogData" && e.attribute("id") == "minivitals") {
            /* filter vitals */
            QDomElement vitalsElement = root.firstChildElement("dialogData").firstChildElement("progressBar");
            emit updateVitals(vitalsElement.attribute("id"), vitalsElement.attribute("value"));
        } else if(e.tagName() == "dialogData" && e.attribute("id") == "spellChoose") {
            QDomElement closeButton = e.firstChildElement("closeButton");
            gameText += closeButton.attribute("value") + ": [<span class=\"bold\">" + closeButton.attribute("cmd") + "</span>]";
        } else if(e.tagName() == "dialogData") {
            QDomElement data = root.firstChildElement("dialogData");
            QDomNodeList labels = data.elementsByTagName("label");
            for(int i = 0; i < labels.count(); i++) {
                QDomNode label = labels.at(i);
                if(label.isElement()) {
                    QString value = label.toElement().attribute("value");
                    gameText += value + " ";
                }
            }
        } else if(e.tagName() == "indicator") {
            /* filter player status indicator */
            //<indicator id="IconKNEELING" visible="n"/><indicator id="IconPRONE" visible="n"/>
            emit updateStatus(e.attribute("visible"), e.attribute("id"));
        } else if(e.tagName() == "crtrStatus") {
            // <crtrStatus exist="120120457" hostile="1" stunned="1"/> —
            // entry encoding: "exist flag flag ..." (flags whose value
            // is "1"; an absent flag means false).
            QString entry = e.attribute("exist");
            if(!entry.isEmpty()) {
                const QDomNamedNodeMap attributes = e.attributes();
                for(int index = 0; index < attributes.count(); ++index) {
                    const QDomAttr attribute =
                            attributes.item(index).toAttr();
                    if(attribute.name() == "exist") continue;
                    if(attribute.value() == "1") {
                        entry += " " + attribute.name();
                    }
                }
                pendingCreatures.append(entry);
                pendingCreatureSnapshot = true;
            }
        } else if(e.tagName() == "left") {
            /* filter player wielding in left hand */
            emit updateWieldLeft(e.text(), e.attribute("noun"),
                                 e.attribute("exist"));
            gameDataContainer->setLeft(e.text());
            gameDataContainer->setLeftNoun(e.attribute("noun"));
            gameDataContainer->setLeftId(e.attribute("exist"));
        } else if(e.tagName() == "right") {
            /* filter player wielding in right hand */
            emit updateWieldRight(e.text(), e.attribute("noun"),
                                  e.attribute("exist"));
            gameDataContainer->setRight(e.text());
            gameDataContainer->setRightNoun(e.attribute("noun"));
            gameDataContainer->setRightId(e.attribute("exist"));
        } else if(e.tagName() == "spell") {
            emit updateSpell(e.text());
        } else if(e.tagName() == "streamWindow") {
            if(e.attribute("id") == "main") {
                /* filter main window title */
                QString title = e.attribute("subtitle");
                gameDataContainer->setRoomName(title.mid(3));
                // The subtitle may carry the room's game id as a
                // trailing "(1234)"; when it does not, keep whatever
                // <nav rm=...> supplied for this room.
                static const QRegularExpression subtitleRoomId("\\((\\d+)\\)\\s*$");
                const QRegularExpressionMatch idMatch = subtitleRoomId.match(title);
                if(idMatch.hasMatch()) {
                    gameDataContainer->setRoomNumber(idMatch.captured(1));
                    GrayEngine::TravelDebug::log("parser",
                        QStringLiteral("subtitle room=%1")
                            .arg(idMatch.captured(1)));
                }
                emit setMainTitle(" (" + this->charName + ")" + title);
                //emit updateRoomWindowTitle(title);
            } else {
                emit registerStreamWindow(e.attribute("id"), e.attribute("title"));
            }
        } else if(e.tagName() == "nav") {
            // The game announces each room change with <nav rm='id'/>
            // (captured live 2026-08-13); the machine-readable id is the
            // primary room-number source and is sent regardless of the
            // FLAG ShowRoomID display setting (verified live 2026-08-13
            // on a StormFront-identified connection with the flag off).
            // An absent attribute clears the number at the room boundary.
            gameDataContainer->setRoomNumber(e.attribute("rm"));
            // Leaving a room with items still at the feet is a script
            // failure elsewhere (user, 2026-08-27); the display list
            // simply resets at every room boundary.
            gameDataContainer->clearFeetItems();
            navSeenForRoomPush = true;
            roomPushId = e.attribute("rm");
            GrayEngine::TravelDebug::log("parser",
                QStringLiteral("nav rm='%1' (push armed)")
                    .arg(e.attribute("rm")));
            emit writeScriptMessage("{nav}");
        } else if(e.tagName() == "component") {                        
            if(e.attribute("id").startsWith("exp")) {
                QString text = e.text();
                QString id = e.attribute("id").mid(4);

                if(id != "tdp") {
                    if(!text.isEmpty()) {
                        const bool brief = e.elementsByTagName("d").count() != 0;
                        bool gained = false;
                        const QDomNodeList presets = e.elementsByTagName("preset");
                        for(int i = 0; i < presets.count(); ++i) {
                            if(presets.at(i).toElement().attribute("id") == "whisper") {
                                gained = true;
                                break;
                            }
                        }

                        if(!brief) {
                            gameDataContainer->setExpField(false, id, text);                            
                        } else {
                            gameDataContainer->setExpField(true, id, text);
                        }
                        emit experienceChanged(id, text, brief);
                        QString displayText = text;
                        if(gained) {
                            // Warlock retains the named preset on the component value.
                            // Carry the experience "whisper" preset through GrayDR's
                            // asynchronous writer; ExpWindow removes this marker.
                            displayText.prepend(QChar(0xE000));
                        }
                        emit updateExpWindow(id, displayText);
                    } else {
                        gameDataContainer->removeExpField(id);
                        emit experienceRemoved(id);
                        emit updateExpWindow(id, text);
                    }
                }
            } else if(e.attribute("id").startsWith("room")) {
                QString id = e.attribute("id");
                if(id.endsWith("desc")) {                                                           
                    QString roomDesc = e.text();
                    TextUtils::plainToHtml(roomDesc);
                    gameDataContainer->setRoomDesc(roomDesc);
                } else if (id.endsWith("objs")) {
                    QString text = this->traverseXmlNode(e, QString("")).trimmed();
                    gameDataContainer->setRoomObjsData(text);
                    gameDataContainer->setRoomMonstersBold(text);

                    QString roomObjs = e.text();
                    TextUtils::plainToHtml(roomObjs);
                    gameDataContainer->setRoomObjs(roomObjs);
                } else if (id.endsWith("players")) {
                    QString roomPlayers = e.text();
                    TextUtils::plainToHtml(roomPlayers);
                    gameDataContainer->setRoomPlayers(roomPlayers);
                } else if (id.endsWith("exits")) {
                    QString roomExits = this->traverseXmlNode(e, QString(""));
                    gameDataContainer->setRoomExits(roomExits);
                } else if (id.endsWith("extra")) {
                    QString roomExtra = e.text();
                    TextUtils::plainToHtml(roomExtra);
                    gameDataContainer->setRoomExtra(roomExtra);
                }
                GrayEngine::TravelDebug::log("parser",
                    QStringLiteral("component '%1' -> updateRoomWindow "
                                   "(container room=%2)")
                        .arg(e.attribute("id"))
                        .arg(gameDataContainer->getRoomNumber()));
                // Tirax 2026-12-02 (Calahaan, Copper Workroom): published
                // per component, a new room went out first with the LAST
                // room's player list (players come after the description),
                // travel took its number as arrival, and the room search
                // saw nobody. After a <nav>, the room waits for its compass
                // and goes out once, whole. A component with no <nav> before
                // it (someone walking in) still publishes at once.
                if(navSeenForRoomPush)
                    roomPublishDeferred = true;
                else
                    publishRoomUpdate();
            }
        } else if(e.tagName() == "clearStream") {
            if(e.attribute("id") == "percWindow") {
                scheduled.insert(e.attribute("id"), QStringList());
                this->activeSpells.clear();
            } else if(e.attribute("id") == "group") {
                scheduled.insert(e.attribute("id"), QStringList());
                this->group.clear();
            } else if(e.attribute("id") == "experience") {
                foreach(QString key, gameDataContainer->getExp().keys()) {
                    emit updateExpWindow(key, "");
                }
                gameDataContainer->clearExp();
                emit experienceRefreshStarted();
            } else {
                emit clearStreamWindow(e.attribute("id"));
            }
        } else if (e.tagName() == "pushBold") {
            bold = true;
        } else if (e.tagName() == "popBold") {
            if(root.text() == "") gameText += "&nbsp;";
            bold = false;
        } else if (e.tagName() == "a") {
            gameText += "<a href=\"" + e.attribute("href") + "\">" + e.text() + "</a>";
        }
    }
    return gameText == "";
}

/*
 * in: <d cmd='urchin guide Leth Deriel, Sana'ati Dyaus Drui'tas'>Leth Deriel, Sana'ati Dyaus Drui'tas</d>
 * out: <d cmd='urchin guide Leth Deriel, Sana&apos;ati Dyaus Drui&apos;tas'>Leth Deriel, Sana'ati Dyaus Drui'tas</d>
 */
QString XmlParserThread::fixCmdUnescapedTags(QString text) {
    if (text.contains("<d cmd='")) {
        QStringList cmds = text.split("</d>");
        for(int i = 0; i < cmds.length(); i++) {
            QRegularExpression rx("<d cmd='(.*)'>");
            QRegularExpressionMatchIterator matchIterator = rx.globalMatch(cmds[i]);
            while (matchIterator.hasNext()) {
                QRegularExpressionMatch match = matchIterator.next();
                if (match.hasMatch()) {
                    int start = match.capturedStart(1);
                    int end = match.capturedEnd(1);
                    cmds[i].remove(start, end - start);
                    QString captured = match.captured(1);
                    TextUtils::escapeSingleQuotes(captured);
                    cmds[i].insert(start, captured);
                }
            }
        }
        text = cmds.join("</d>");
    }
    return text;
}

QString XmlParserThread::fixUnclosedStreamTags(QString data) {
    int tagCount = data.count("<pushStream") - data.count("</pushStream>");
    int index = data.indexOf("</pushStream>");
    for(int i = 0; i < tagCount; i++) {
        data.insert(index, "</pushStream>");
    }
    return data;
}

void XmlParserThread::processPushStream(QString data) {
    data = this->wrapRoot(data);

    QDomDocument doc("pushStream");
    if(!doc.setContent(data)) {
        if(!doc.setContent(this->fixUnclosedStreamTags(data))) {
            this->warnInvalidXml("push-stream-doc", data);
            return;
        }
    }

    QDomElement root = doc.documentElement();
    QDomNode n = root.firstChild();

    QDomElement e = n.toElement();

    if(e.attribute("id") == "talk") {
        QString text = this->traverseXmlNode(e, QString("")).trimmed();
        if(!text.isEmpty()) {
            QDomElement element = e.firstChild().toElement();
            if(element.attribute("id") == "thought") {
                emit updateThoughtsWindow(addTime(text));
            } else {
                emit updateConversationsWindow(addTime(text));
            }
        }
    } else if(e.attribute("id") == "logons") {
        const QString text = root.text().trimmed();
        emit updateArrivalsWindow(addTime(text));
        if(!text.isEmpty()) this->writeTextLines(text);
    } else if(e.attribute("id") == "inv") {
        // Preserve <d cmd="..."> evidence (exist ids and retrieval chains)
        // for the engine projection. ParserSignalBridge strips the markup for
        // legacy display consumers after SessionState has materialized it.
        const QStringList inventory =
            this->traverseXmlNode(e, QString("")).split("\n");
        gameDataContainer->setInventory(inventory);
        emit updateInventory(inventory);
    } else if(e.attribute("id") == "room") {
        // ignored
        // <compDef id='room desc'/> ..
    } else if(e.attribute("id") == "combat") {
        QString text = this->traverseXmlNode(e, QString("")).trimmed();
        if(text.contains(rxDmg)) text.replace("class=\"bold\"", "class=\"damage\"");
        emit updateCombatWindow(text);
        if(!text.isEmpty()) this->writeTextLines(text);
    } else if(e.attribute("id") == "assess") {
        QString ass = root.text().trimmed();
        if(!ass.isEmpty()) this->writeTextLines(ass);
    } else if(e.attribute("id") == "thoughts") {                        
        QString text = this->traverseXmlNode(e, QString("")).trimmed();
        emit updateThoughtsWindow(addTime(text));
    } else if(e.attribute("id") == "death") {
        const QString text = root.text().trimmed();
        emit updateDeathsWindow(addTime(text));
        if(!text.isEmpty()) this->writeTextLines(text);
    } else if(e.attribute("id") == "atmospherics") {
        QString atmo = root.text().trimmed();
        if(!atmo.isEmpty()) {
            emit updateAtmosphericsWindow(atmo);
            this->writeTextLines(atmo);
        }
    } else if(e.attribute("id") == "whispers") {
        emit updateConversationsWindow(addTime(this->traverseXmlNode(e, QString("")).trimmed()));
    } else if(e.attribute("id") == "familiar") {
        QDomElement next = e.firstChild().nextSibling().toElement();
        QString text;
        if(next.tagName() == "pushStream") {
            text = this->traverseXmlNode(next, QString(""));
        } else {
            text = this->traverseXmlNode(e, QString(""));
        }
        emit updateFamiliarWindow(text);
        if(!text.trimmed().isEmpty()) this->writeTextLines(text);
    } else if(e.attribute("id") == "ooc") {
        QString text = this->traverseXmlNode(e, QString("")).trimmed();
        QDomElement element = e.firstChild().toElement();
        if(element.tagName() == "preset") {
            // ignore speech in ooc stream; duplicated from whisper stream
            // emit updateConversationsWindow(addTime(text));
        } else {            
            this->writeTextLines(text);
        }
    } else if(e.attribute("id") == "percWindow") {
        QDomElement element = e.firstChild().toElement();
        if(element.tagName() == "b") {
            activeSpells += toString(element);
        } else {
            activeSpells += root.text();
        }
        QStringList list = activeSpells.split("\n", QString::SkipEmptyParts);
        scheduled.insert(e.attribute("id"), list);
    } else if(e.attribute("id") == "shopWindow") {
        this->writeTextLines(toString(e));
    } else if(e.attribute("id") == "group") {
        group += root.text();
        QStringList list = group.split("\n", QString::SkipEmptyParts);
        scheduled.insert(e.attribute("id"), list);
    } else if(e.attribute("id") == "chatter") {
        QString text = this->traverseXmlNode(e, QString("")).trimmed();
        emit updateThoughtsWindow(addTime(text));
    } else if(e.tagName() == "pushStream") {
        emit writeStreamWindow(e.attribute("id"), e.text());
    } else {
        this->warnUnknownEntity("push-stream", data);
    }
}

QString XmlParserThread::traverseXmlNode(QDomElement element, QString text) {
    for(QDomNode node = element.firstChild(); !node.isNull(); node = node.nextSibling()) {
        //qDebug() << node.nodeName();
        if(node.isText()) {
            QDomText t = node.toText();
            if (!t.isNull()) {
                QString plain = t.data();
                TextUtils::plainToHtml(plain);
                text += plain;
            }
        } else if (node.isElement()) {
            QDomElement el = node.toElement();
            if(el.tagName() == "style") {
                if(el.attribute("id") == "roomName") {
                    text += "<span class=\"room-name\">";
                } else if (el.attribute("id") == "") {
                    text += "</span>";
                }
            } else if(el.tagName() == "preset") {
                if(el.attribute("id") == "speech") {
                    text += "<span class=\"speech\">";
                } else if(el.attribute("id") == "whisper") {
                    text += "<span class=\"whisper\">";
                } else if(el.attribute("id") == "thought") {
                    text += "<span class=\"thinking\">";
                }
                text = this->traverseXmlNode(node.toElement(), text);
                text += "</span>";
            } else if(el.tagName() == "b") {
                text += "<span class=\"speech\">";
                text = this->traverseXmlNode(node.toElement(), text);
                text += "</span>";
            } else if(el.tagName() == "a" || el.tagName() == "d") {
                // Preserve the command (item exist id) for the engine
                // journal; the display ignores the extra attribute.
                const QString command = el.attribute("cmd").toHtmlEscaped();
                text += command.isEmpty()
                    ? "<span class=\"link\">"
                    : "<span class=\"link\" cmd=\"" + command + "\">";
                text = this->traverseXmlNode(node.toElement(), text);
                text += "</span>";
            } else if(el.tagName() == "pushBold") {
                text += "<span class=\"bold\">";
            } else if(el.tagName() == "popBold") {
                text += "</span>";
            } else {
                text = this->traverseXmlNode(node.toElement(), text);
            }
        }
    }
    return text;
}

void XmlParserThread::processDynaStream(QString data) {    
    data = this->processMonoOutput(data);
    data = this->wrapRoot(data);

    QDomDocument doc("dynaStream");
    if(!doc.setContent(data)) {
        this->warnInvalidXml("dyna-stream-doc", data);
        return;
    }

    QDomElement root = doc.documentElement();
    QDomNode n = root.firstChild();

    QDomElement e = n.toElement();
    if(e.attribute("id") == "spellInfo") {
        this->writeTextLines(e.text());
    } else if(e.attribute("id") == "spells") {
        this->writeTextLines(root.text());
    } else {
        this->warnUnknownEntity("dynaStream", data);
    }
}

void XmlParserThread::warnUnknownEntity(QString ref, QString xml) {
    qDebug() << tr("unknown xml event (%1): %2").arg(ref, xml);
}

void XmlParserThread::warnInvalidXml(QString ref, QString xml) {
    qDebug() << tr("invalid xml (%1): %2").arg(ref, xml);
}

QString XmlParserThread::parseTalk(QDomElement element) {
    if(element.attribute("id") == "speech") {
        return tr("<span class=\"speech\">%1</span>").arg(element.text());
    } else if(element.attribute("id") == "thought") {
        return tr("<span class=\"thinking\">%1</span>").arg(element.text());
    } else if(element.attribute("id") == "whisper") {
        return tr("<span class=\"whisper\">%1</span>").arg(element.text());
    } else if(element.tagName() == "b") {
        return tr("<span class=\"speech\">%1</span>").arg(element.text());
    } else {
        this->warnUnknownEntity("parse-preset", toString(element));
    }
    return "";
}

void XmlParserThread::runScheduledEvents() {
    if(scheduled.empty()) return;

    QHashIterator<QString, QVariant> i(scheduled);
    while (i.hasNext()) {
        i.next();
        this->runEvent(i.key(), i.value());
        scheduled.remove(i.key());
    }
}

void XmlParserThread::runEvent(QString event, QVariant data) {
    if(event == "percWindow") {
        gameDataContainer->setActiveSpells(data.toStringList());
        emit updateActiveSpells(data.toStringList());
        emit updateSpellWindow(data.toStringList().join("\n"));        
    } else if(event == "group") {
        const QString text = data.toStringList().join("\n") + "\n";
        emit updateGroupWindow(text);
        if(!text.trimmed().isEmpty()) this->writeTextLines(text);
    } else {    
        qDebug() << tr("Event \"%1\" not found").arg(event);
    }
}

QString XmlParserThread::toString(QDomElement element) {
    QString str;
    QTextStream stream(&str);
    element.save(stream, QDomNode::ElementNode);
    return str;
}

QString XmlParserThread::stripTags(QString line) {
    QXmlStreamReader xml(line);
    QString textString;
    while (!xml.atEnd()) {
        if (xml.readNext() == QXmlStreamReader::Characters) {
            textString += xml.text();
        }
    }
    return textString;
}

void XmlParserThread::writeTextLines(QString text) {
    for(QString line: text.split('\n')) {
        publishText(line.toLocal8Bit(), false);
    }
}

void XmlParserThread::publishText(QByteArray text, bool isPrompt) {
    if(!isPrompt) trackFeetItems(QString::fromUtf8(text));
    emit writeText(text, isPrompt);
    emit writeEngineText(std::move(text), isPrompt, currentIngressSequence);
}

// Items at the character's feet exist only as prose — the landing line
// and the pickup line; there is no XML marker (baselines checked
// 2026-08-27). One cheap contains() gates each regex, so the per-line
// cost on the hot path is a substring scan.
void XmlParserThread::trackFeetItems(QString line) {
    static const QRegularExpression tags(QStringLiteral("<[^>]*>"));
    if(line.contains(QStringLiteral(" at your feet"))) {
        QString plain = line;
        plain.remove(tags);
        static const QRegularExpression lands(QStringLiteral(
            "^(?:The|A|An|Some|Your)\\s+(.+?)\\s+(?:lands?|falls?) at your feet"));
        const QRegularExpressionMatch landed = lands.match(plain.trimmed());
        if(landed.hasMatch()) {
            gameDataContainer->addFeetItem(landed.captured(1).trimmed());
            publishRoomUpdate();
            return;
        }
    }
    if(line.contains(QStringLiteral("You pick up"))) {
        QString plain = line;
        plain.remove(tags);
        static const QRegularExpression pickup(QStringLiteral(
            "^You pick up (?:your |the |a |an |some )?(.+?)(?: lying at your feet)?[.!]?$"));
        const QRegularExpressionMatch picked = pickup.match(plain.trimmed());
        if(picked.hasMatch()
                && gameDataContainer->removeFeetItemByNoun(picked.captured(1))) {
            publishRoomUpdate();
        }
    }
}

void XmlParserThread::publishRoomUpdate() {
    emit updateRoomWindow();
    emit updateEngineRoomWindow(currentIngressSequence);
}

QString XmlParserThread::addTime(QString data) {
    return data + " <span class=\"body\">[" + QTime::currentTime().toString("h:mm ap") + "]</span>";
}

QString XmlParserThread::wrapRoot(QString data) {
    return "<root>" + data + "</root>";
}

QString XmlParserThread::wrapCdata(QString data) {
    return "<![CDATA[" + data + "]]>";
}
