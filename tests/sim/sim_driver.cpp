/** @file sim_driver.cpp
 *  @brief class Sim: game setup, sending commands, the bot and the invariants.
 *  @ingroup Tests
 */

#include "sim_driver.h"
#include "game/server_turn_service.h"

#include "sim_probes.h"
#include "sim_scenario_emit.h"

namespace sim
{

Sim::Sim(const Options &_opt)
    : opt(_opt), seededRng(_opt.seed), botRng(_opt.seed ^ 0x5151515151515151ULL),
      probeRng(_opt.seed ^ 0xA5A5A5A5A5A5A5A5ULL)
{
}

Sim::~Sim()
{
    delete game;
    for (auto *ui : uis) {
        delete ui;
    }
    rng = nullptr;
}

Result Sim::run()
{
    rng = &seededRng;
    QElapsedTimer timer;
    timer.start();
    try {
        if (opt.probeCard.isEmpty()) {
            runGame();
        } else {
            runProbe();
        }
    } catch (const std::exception &e) {
        fail("hang/crash", QString("exception: ") + e.what());
    }
    result.turnsPlayed = turnsDone;
    result.wallMs = timer.elapsed();
    if (!opt.probeCard.isEmpty()) {
        classifyProbe();
    }
    if (!result.error.isEmpty()) {
        writeBundle();
    }
    return result;
}

bool Sim::fail(const QString &invariant, const QString &detail)
{
    if (!failed) {
        failed = true;
        result.invariant = invariant;
        result.error = invariant + ": " + detail;
    }
    return false;
}

QString Sim::repro() const
{
    QStringList parts = {"sim_runner", "--decks"};
    for (const DeckFile &d : decks) {
        parts << d.path;
    }
    parts << "--cards" << opt.cards << "--seed" << QString::number(opt.seed) << "--turns" << QString::number(opt.turns)
          << "--policy" << opt.policy << "--invariants" << opt.invariants;
    if (opt.probeUndo) {
        parts << "--probe-undo" << "--probe-rate" << QString::number(opt.probeRate);
    }
    return parts.join(' ');
}

QString Sim::board() const
{
    QStringList lines;
    for (int p = 0; p < SEATS; ++p) {
        if (!players[p]) {
            continue;
        }
        for (const char *z :
             {ZoneNames::TABLE, ZoneNames::HAND, ZoneNames::STACK, ZoneNames::GRAVE, ZoneNames::EXILE}) {
            Server_CardZone *zone = players[p]->getZones().value(z, nullptr);
            if (!zone) {
                continue;
            }
            QStringList names;
            for (const Server_Card *card : zone->getCards()) {
                names << QString("%1#%2%3").arg(card->getName()).arg(card->getId()).arg(card->getTapped() ? "(T)" : "");
            }
            if (!names.isEmpty()) {
                lines << QString("  %1.%2: %3").arg(QChar('A' + p)).arg(z).arg(names.join(", "));
            }
        }
        lines << QString("  %1.life: %2%3")
                     .arg(QChar('A' + p))
                     .arg(life(p))
                     .arg(players[p]->getConceded() ? " (out)" : "");
    }
    return lines.join("\n");
}

void Sim::writeBundle()
{
    const QString base = opt.transcripts.isEmpty() ? QDir::temp().filePath("sim-transcripts") : opt.transcripts;
    const QString dir =
        QString("%1/seed%2-%3").arg(base).arg(opt.seed).arg(QFileInfo(decks[0].path).completeBaseName());
    QDir().mkpath(dir);
    auto write = [&](const QString &name, const QString &text) {
        QFile f(dir + "/" + name);
        if (f.open(QIODevice::WriteOnly | QIODevice::Text)) {
            f.write(text.toUtf8());
        }
    };
    write("repro.txt", repro() + "\n");
    write("violation.txt", result.error + "\n\nboard at failure:\n" + board() + "\n");
    write("commands.txt", commandLog.join("\n") + "\n");
    write("last30.txt", commandLog.mid(qMax(0, int(commandLog.size()) - 30)).join("\n") + "\n");
    result.bundleDir = dir;
}

bool Sim::adversarial() const
{
    return opt.policy == "adversarial";
}

int Sim::pickIndex(int n)
{
    return n <= 1 ? 0 : int(botRng.rand(0, n - 1));
}

bool Sim::coin(int percent)
{
    return int(botRng.rand(0, 99)) < percent;
}

int Sim::poolTotal(int seat) const
{
    if (!players[seat] || players[seat]->getConceded()) {
        return 0;
    }
    const rules::ManaPool p = CostPayer::poolOf(players[seat]);
    return p.w + p.u + p.b + p.r + p.g + p.c;
}

int Sim::life(int p) const
{
    Server_Counter *c = players[p]->getCounters().value(Server_Player::LIFE_COUNTER_ID, nullptr);
    return c ? c->getCount() : 0;
}

QString Sim::seatName(int p)
{
    return QString(QChar('A' + p));
}

int Sim::seatOf(const Server_Player *p) const
{
    for (int i = 0; i < SEATS; ++i) {
        if (players[i] == p) {
            return i;
        }
    }
    return -1;
}

Server_CardZone *Sim::zone(int seat, const char *name) const
{
    return players[seat]->getZones().value(name, nullptr); // null once the player has conceded
}

Response::ResponseCode Sim::send(int seat, const GameCommand &command, const QString &note)
{
    // A card probe plays one card through many commands of its own (undo and redo of mana, every prompt answer): the
    // budget only guards against a loop, so the probe's own bookkeeping commands are not counted and the limits are
    // wider.
    const bool probing = !opt.probeCard.isEmpty();
    const bool ownStep = probing && note.startsWith("probe:");
    const int phaseBudget = probing ? PHASE_BUDGET * 4 : PHASE_BUDGET;
    const int turnBudget = probing ? TURN_BUDGET * 4 : TURN_BUDGET;
    if (!ownStep) {
        ++turnActions;
        ++phaseActions;
    }
    if (phaseActions > phaseBudget) {
        // Say what the bot is stuck on: an unanswerable prompt blocks every later command.
        QString pending;
        const Event_GameStateChanged snap = SimGameAccess::snapshot(game, players[viewerSeat()], true);
        if (snap.has_pending_prompt()) {
            const ServerInfo_Prompt &p = snap.pending_prompt();
            QStringList opts;
            for (int i = 0; i < p.options_size(); ++i) {
                opts << QString::fromStdString(p.options(i).label());
            }
            pending = QString("; pending prompt %1 kind %2 responder %3 min %4 max %5 text \"%6\" options [%7]")
                          .arg(p.prompt_id())
                          .arg(int(p.kind()))
                          .arg(p.responder_player_id())
                          .arg(p.min())
                          .arg(p.max())
                          .arg(QString::fromStdString(p.text()), opts.join(QLatin1String(" | ")));
        }
        fail("1 hang", QString("more than %1 actions in one phase%2").arg(phaseBudget).arg(pending));
    }
    if (turnActions > turnBudget) {
        fail("1 hang", QString("more than %1 actions in one turn").arg(turnBudget));
    }
    if (recordSteps) {
        recordStep(seat, command);
    }
    delete lastRc;
    lastRc = new ResponseContainer(0);
    GameEventStorage ges;
    lastCode = players[seat]->processGameCommand(command, *lastRc, ges);
    lastRefusalReason.clear();
    for (const GameEventStorageItem *item : ges.getGameEventList()) {
        const GameEvent &ev = item->getGameEvent();
        if (ev.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice &n = ev.GetExtension(Event_GameLogNotice::ext);
            if (n.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED && lastRefusalReason.isEmpty()) {
                lastRefusalReason = QString::fromStdString(n.reason());
            }
        }
    }
    ges.sendToGame(game);
    commandLog << QString("[t%1 %2 %3] %4 %5 -> code %6")
                      .arg(turnsDone)
                      .arg(seatName(game->turn().getActivePlayer() >= 0 ? game->turn().getActivePlayer() : 0))
                      .arg(game->turn().getActivePhase() >= 0 && game->turn().getActivePhase() <= 10
                               ? kPhaseNames[game->turn().getActivePhase()]
                               : "?")
                      .arg(seatName(seat),
                           QString::fromStdString(command.ShortDebugString()) + (note.isEmpty() ? "" : "  # " + note) +
                               (lastRefusalReason.isEmpty() ? "" : "  [refused: " + lastRefusalReason + "]"))
                      .arg(int(lastCode));
    if (qEnvironmentVariableIsSet("SIM_TRACE")) {
        std::cerr << commandLog.last().toStdString() << std::endl;
    }
    checkInvariants(false);
    return lastCode;
}

void Sim::sendPass(int seat, const GameCommand &pass, const QString &note)
{
    for (int tries = 0; tries < 8 && !failed; ++tries) {
        if (send(seat, pass, note) == Response::RespOk || game->waitingTriggers().isEmpty()) {
            return;
        }
        phaseActions = 0;
        resolveStack();
        answerPrompts();
        for (int i = 0; i < SEATS && !failed; ++i) {
            QList<int> left;
            for (const Server_Card *card :
                 zone(i, ZoneNames::STACK) ? zone(i, ZoneNames::STACK)->getCards() : QList<Server_Card *>()) {
                // The last tries skip whatever is still there (a trigger under a spell that doesn't resolve).
                if (card->isOfferedTrigger() && (refusedStack.contains(card->getId()) || tries >= 6)) {
                    left << card->getId();
                }
            }
            for (int id : left) {
                if (zone(i, ZoneNames::STACK)->getCard(id)) {
                    send(i, moveCmd(i, ZoneNames::STACK, ZoneNames::GRAVE, id), "skip the trigger");
                }
            }
        }
        phaseActions = 0;
    }
}

void Sim::newPhase(int phase)
{
    phaseActions = 0;
    int poolBefore[SEATS];
    for (int i = 0; i < SEATS; ++i) {
        poolBefore[i] = poolTotal(i);
    }
    GameCommand c;
    c.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
    sendPass(game->turn().getActivePlayer(), c, "phase");
    for (int i = 0; i < SEATS; ++i) {
        result.manaFloatingLost += qMax(0, poolBefore[i] - poolTotal(i)); // what the server emptied at the step change
    }
    checkInvariants(true); // reconnect parity once per phase
    if (adversarial() && !failed) {
        respondWithInstants(game->turn().getActivePlayer(), 0);
    }
}

QString Sim::loadScripts()
{
    QSet<QString> names;
    for (const DeckFile &d : decks) {
        for (const QString &n : d.counts.keys()) {
            names.insert(n);
        }
    }
    for (const QString &name : names) {
        const QString file = scriptFile(name);
        const QString text = readFile(opt.cards + "/" + file);
        if (text.isEmpty()) {
            return "no script " + file + " in " + opt.cards;
        }
        server.library.addScript(file, text);
        for (const QString &type : gameinv::scriptCounterTypes(text)) {
            if (!exileCounterTypes.contains(type)) {
                exileCounterTypes << type;
            }
        }
        facts[name] = parseFacts(name, text);
    }
    // The real server indexes <cardsfolder>/../tokenscripts; without it token-making cards probe as "no token script".
    server.library.indexTokens(opt.cards + "/../tokenscripts");
    return {};
}

bool Sim::startGame()
{
    for (int i = 0; i < SEATS; ++i) {
        users[i].set_name(std::string(1, char('A' + i)));
        users[i].set_user_level(ServerInfo_User::IsRegistered);
        uis[i] = new QuietUserInterface(&server, users[i]);
    }
    GameConfig config{.creatorInfo = users[0],
                      .gameId = 1,
                      .description = QString(),
                      .password = QString(),
                      .maxPlayers = SEATS,
                      .gameTypes = QList<int>(),
                      .onlyBuddies = false,
                      .onlyRegistered = false,
                      .spectatorsAllowed = false,
                      .spectatorsNeedPassword = false,
                      .spectatorsCanTalk = false,
                      .spectatorsSeeEverything = false,
                      .startingLifeTotal = 40,
                      .shareDecklistsOnLoad = false,
                      .shufflePlayers = false,
                      .commanderRules = false,
                      .automateCardEffects = true};
    ResponseContainer rc{0};
    game = new Server_Game(config, &room);
    for (auto *ui : uis) {
        game->addPlayer(ui, rc, GameRoleInfo{}, false);
    }
    const auto all = game->getPlayers();
    for (int i = 0; i < SEATS; ++i) {
        players[i] = qobject_cast<Server_Player *>(all.value(i));
        if (!players[i]) {
            return fail("setup", "could not seat the players");
        }
    }
    for (int i = 0; i < SEATS; ++i) {
        GameCommand select;
        select.MutableExtension(Command_DeckSelect::ext)->set_deck(decks[i].text.toStdString());
        if (send(i, select, "deck select") != Response::RespOk) {
            return fail(
                "setup",
                QString("Command_DeckSelect refused for seat %1 (code %2)").arg(seatName(i)).arg(int(lastCode)));
        }
    }
    for (int i = 0; i < SEATS; ++i) {
        GameCommand ready;
        ready.MutableExtension(Command_ReadyStart::ext)->set_ready(true);
        if (send(i, ready, "ready") != Response::RespOk) {
            return fail("setup", "Command_ReadyStart refused");
        }
    }
    // The server queues the start on the event loop; there is none here, so run what that slot would run.
    QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
    if (!game->getGameStarted()) {
        return fail("setup", "the game did not start");
    }
    for (int i = 0; i < SEATS; ++i) {
        int n = 0;
        for (Server_CardZone *z : players[i]->getZones()) {
            n += int(z->getCards().size());
        }
        initialCards[i] = n;
        if (n != decks[i].size()) {
            return fail(
                "2 card conservation",
                QString("seat %1 has %2 cards at start, deck has %3").arg(seatName(i)).arg(n).arg(decks[i].size()));
        }
    }
    for (int i = 0; i < SEATS; ++i) {
        GameCommand keep;
        keep.MutableExtension(Command_KeepHand::ext);
        if (send(i, keep, "keep") != Response::RespOk) {
            return fail("setup", "Command_KeepHand refused");
        }
    }
    // Randomise libraries from the seed, then deal seven.
    for (int i = 0; i < SEATS; ++i) {
        GameCommand shuffle;
        shuffle.MutableExtension(Command_Shuffle::ext)->set_zone_name(ZoneNames::DECK);
        send(i, shuffle, "shuffle");
    }
    for (int i = 0; i < SEATS; ++i) {
        if (zone(i, ZoneNames::HAND)->getCards().isEmpty()) {
            GameCommand draw;
            draw.MutableExtension(Command_DrawCards::ext)->set_number(7);
            send(i, draw, "opening hand");
        }
    }
    if (game->turn().getActivePlayer() < 0) {
        GameCommand next;
        next.MutableExtension(Command_NextTurn::ext);
        send(0, next, "first turn");
    }
    return !failed;
}

void Sim::runGame()
{
    for (int i = 0; i < SEATS; ++i) {
        QString err;
        if (i >= opt.decks.size() || !loadDeck(opt.decks[i], decks[i], err)) {
            fail("setup", err.isEmpty() ? "need four decks" : err);
            return;
        }
    }
    if (const QString err = loadScripts(); !err.isEmpty()) {
        fail("setup", err);
        return;
    }
    if (!startGame()) {
        return;
    }
    const int total = opt.turns * SEATS;
    for (int t = 0; t < total && !failed; ++t) {
        if (aliveCount() < 2 || !game->getGameStarted()) {
            break;
        }
        playTurn(t);
        ++turnsDone;
        checkpoint(false);
    }
    checkpoint(true);
}

int Sim::viewerSeat() const
{
    for (int i = 0; i < SEATS; ++i) {
        if (!players[i]->getConceded()) {
            return i;
        }
    }
    return 0;
}

int Sim::aliveCount() const
{
    int n = 0;
    for (int i = 0; i < SEATS; ++i) {
        n += players[i] && !players[i]->getConceded() ? 1 : 0;
    }
    return n;
}

void Sim::playTurn(int turnIndex)
{
    turnActions = 0;
    const int me = game->turn().getActivePlayer();
    if (me < 0 || me >= SEATS || players[me]->getConceded()) {
        passTurn();
        return;
    }
    newPhase(0);
    // Untap by hand (the server does not untap for a client), then draw; the very first turn skips the draw.
    const QList<Server_Card *> toUntap = zone(me, ZoneNames::TABLE)->getCards();
    for (Server_Card *card : toUntap) {
        if (zone(me, ZoneNames::TABLE) && zone(me, ZoneNames::TABLE)->getCards().contains(card) && card->getTapped()) {
            GameCommand c;
            auto *cmd = c.MutableExtension(Command_SetCardAttr::ext);
            cmd->set_zone(ZoneNames::TABLE);
            cmd->set_card_id(card->getId());
            cmd->set_attribute(AttrTapped);
            cmd->set_attr_value("0");
            send(me, c, "untap " + card->getName());
        }
    }
    newPhase(2);
    if (turnIndex > 0) {
        GameCommand draw;
        draw.MutableExtension(Command_DrawCards::ext)->set_number(1);
        send(me, draw, "draw step");
    }
    answerPrompts();
    newPhase(MAIN1);
    mainPhase(me);
    if (failed) {
        return;
    }
    combat(me);
    if (failed || players[me]->getConceded()) {
        checkEliminations();
        passTurn();
        return;
    }
    newPhase(MAIN2);
    mainPhase(me);
    newPhase(END_STEP);
    discardToSeven(me);
    checkEliminations();
    passTurn();
}

void Sim::passTurn()
{
    if (aliveCount() < 2 || !game->getGameStarted()) {
        return; // game over: nobody left to pass the turn to
    }
    const int from = game->turn().getActivePlayer() >= 0 ? game->turn().getActivePlayer() : 0;
    GameCommand next;
    next.MutableExtension(Command_NextTurn::ext);
    sendPass(from, next, "pass turn");
    answerPrompts();
}

void Sim::checkEliminations()
{
    for (int i = 0; i < SEATS; ++i) {
        if (!players[i]->getConceded() && life(i) <= 0) {
            GameCommand c;
            c.MutableExtension(Command_Concede::ext);
            send(i, c, "eliminated (life <= 0)");
        }
    }
}

void Sim::discardToSeven(int me)
{
    Server_CardZone *hand = zone(me, ZoneNames::HAND);
    while (hand->getCards().size() > 7 && !failed) {
        GameCommand c;
        auto *cmd = c.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(players[me]->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(hand->getCards().last()->getId());
        cmd->set_target_player_id(players[me]->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_x(0);
        cmd->set_y(0);
        if (send(me, c, "discard to hand size") != Response::RespOk) {
            break;
        }
    }
}

void Sim::answerPrompts()
{
    for (int guard = 0; guard < 20 && !failed; ++guard) {
        if (qEnvironmentVariableIsSet("SIM_TRACE")) {
            std::cerr << "snap viewer " << viewerSeat() << std::endl;
        }
        const Event_GameStateChanged snap = SimGameAccess::snapshot(game, players[viewerSeat()], true);
        if (qEnvironmentVariableIsSet("SIM_TRACE")) {
            std::cerr << "snap ok" << std::endl;
        }
        if (!snap.has_pending_prompt()) {
            return;
        }
        const ServerInfo_Prompt &prompt = snap.pending_prompt();
        const int responder = int(prompt.responder_player_id());
        int seat = -1;
        for (int i = 0; i < SEATS; ++i) {
            if (players[i]->getPlayerId() == responder) {
                seat = i;
            }
        }
        if (seat < 0) {
            seat = 0;
        }
        // Try the first legal choice, then the other options one by one, then cancel.
        QList<GameCommand> attempts;
        if (adversarial()) {
            attempts << adversarialAnswer(prompt);
        }
        const int optionCount = prompt.options_size();
        // A re-asked prompt for the same source rotates the starting option, so a mode with no legal target is not
        // retried forever.
        const int rotate = modeRotation[int(prompt.source_card_id())]++;
        const int tries = prompt.kind() == ServerInfo_Prompt::PICK_TEXT ? 8 : qMax(1, optionCount);
        for (int k = 0; k < tries; ++k) {
            const int first = (k + rotate) % qMax(1, optionCount);
            GameCommand c;
            auto *cmd = c.MutableExtension(Command_PromptResponse::ext);
            cmd->set_prompt_id(prompt.prompt_id());
            switch (prompt.kind()) {
                case ServerInfo_Prompt::DIVIDE:
                    for (int i = 0; i < optionCount; ++i) {
                        cmd->add_amount(i == first ? int(prompt.total()) : 0);
                    }
                    break;
                case ServerInfo_Prompt::PICK_AMOUNTS: {
                    int left = int(prompt.min());
                    for (int i = 0; i < optionCount; ++i) {
                        const int give = i == first ? qMin(left, int(prompt.options(i).max())) : 0;
                        cmd->add_amount(give);
                        left -= give;
                    }
                    break;
                }
                case ServerInfo_Prompt::ORDER_CARDS:
                    for (int i = 0; i < optionCount; ++i) {
                        cmd->add_option(unsigned(i));
                    }
                    break;
                case ServerInfo_Prompt::PICK_TEXT: {
                    // A typed card name ("choose a card name"): the server looks it up and refuses an unknown or
                    // disallowed one.
                    static const QStringList names = {"Lightning Bolt", "Grizzly Bears", "Forest", "Island",
                                                      "Ornithopter",    "Divination",    "Plains", "Swamp"};
                    QString name = names[(k + rotate) % names.size()];
                    if (k == 0 && rotate == 0 && !prompt.source_card_name().empty()) {
                        name = QString::fromStdString(prompt.source_card_name());
                    }
                    cmd->set_text(name.toStdString());
                    break;
                }
                default: {
                    // A card probe takes the first option even where "none" is legal, so a search actually finds
                    // something. The probed card stays in the hand it is cast from: "begin the game with it on the
                    // battlefield" (Leylines) is declined.
                    const bool declineOpeningHand =
                        !opt.probeCard.isEmpty() &&
                        QString::fromStdString(prompt.text()).contains("opening hand", Qt::CaseInsensitive);
                    // Only the probing seat takes an optional choice: another seat taking "you may copy / discard /
                    // pay" each time feeds a chain that never ends.
                    const bool takeOne =
                        !declineOpeningHand &&
                        ((prompt.kind() == ServerInfo_Prompt::CONFIRM && (opt.probeCard.isEmpty() || seat == 0)) ||
                         (!opt.probeCard.isEmpty() && prompt.max() > 0 && seat == 0));
                    const int want = qMax(int(prompt.min()), takeOne ? 1 : 0);
                    for (int i = 0; i < want && i < optionCount; ++i) {
                        cmd->add_option(unsigned((first + i) % optionCount));
                    }
                    break;
                }
            }
            attempts << c;
        }
        GameCommand cancel;
        auto *cc = cancel.MutableExtension(Command_PromptResponse::ext);
        cc->set_prompt_id(prompt.prompt_id());
        cc->set_cancel(true);
        attempts << cancel;
        if (!replayAnswers.isEmpty()) {
            GameCommand again = replayAnswers.takeFirst();
            const QList<PickedOption> picks = replayPicks.takeFirst();
            auto *ar = again.MutableExtension(Command_PromptResponse::ext);
            ar->set_prompt_id(prompt.prompt_id());
            if (!picks.isEmpty() && ar->option_size() == picks.size()) {
                // The same choices by what they are, not by position: the options can come in another order now. The
                // same card first; by name only when its id is not on offer any more (it came back under a new one).
                QList<int> picked(picks.size(), -1);
                const auto find = [&](int at, const auto &matches) {
                    for (int i = 0; i < optionCount && picked[at] < 0; ++i) {
                        if (!picked.contains(i) && matches(pickedOption(prompt.options(i)))) {
                            picked[at] = i;
                        }
                    }
                };
                for (int at = 0; at < picks.size(); ++at) {
                    const PickedOption &pick = picks[at];
                    find(at, [&](const PickedOption &o) {
                        return pick.cardId >= 0 && o.cardId == pick.cardId && o.playerId == pick.playerId &&
                               o.zone == pick.zone && o.label == pick.label;
                    });
                }
                for (int at = 0; at < picks.size(); ++at) {
                    find(at, [&](const PickedOption &o) { return o.label == picks[at].label; });
                }
                const bool all = !picked.contains(-1);
                if (all) {
                    ar->clear_option();
                    for (const int o : picked) {
                        ar->add_option(unsigned(o));
                    }
                }
            }
            attempts.prepend(again);
            ++replayUsed;
        }
        bool answered = false;
        // The server answered "resolve it by hand": re-resolving the same spell only asks again, so the probe notes the
        // refusal once and leaves the spell alone (a player would move it by hand).
        const auto refusedByHand = [&](const QString &why) {
            notes << QString("RESOLVE_REFUSED: %1 code %2: %3")
                         .arg(QString::fromStdString(prompt.source_card_name()))
                         .arg(int(Response::RespContextError))
                         .arg(why);
            refusedStack.insert(resolvingId);
        };
        for (int ai = 0; ai < attempts.size(); ++ai) {
            const GameCommand &attempt = attempts[ai];
            if (send(seat, attempt, "prompt kind " + QString::number(int(prompt.kind()))) == Response::RespOk) {
                ++promptsAnswered;
                answerLog << attempt;
                {
                    QList<PickedOption> picks;
                    for (const unsigned o : attempt.GetExtension(Command_PromptResponse::ext).option()) {
                        picks << (int(o) < prompt.options_size() ? pickedOption(prompt.options(int(o)))
                                                                 : PickedOption());
                    }
                    answerPicks << picks;
                }
                answered = true;
                if (attempt.GetExtension(Command_PromptResponse::ext).cancel()) {
                    ++promptsRejected;
                    if (ai == attempts.size() - 1) {
                        refusedByHand("no option of the prompt could be answered (cancelled)");
                    }
                } else {
                    ++promptsAccepted;
                }
                break;
            }
            // A refused attempt can still close the prompt (no legal target for that mode): treat that as handled.
            const Event_GameStateChanged after = SimGameAccess::snapshot(game, players[viewerSeat()], true);
            if (!after.has_pending_prompt() || after.pending_prompt().prompt_id() != prompt.prompt_id()) {
                ++promptsClosedByRefusal;
                ++promptsRejected;
                answered = true;
                if (!lastRefusalReason.isEmpty()) {
                    refusedByHand(lastRefusalReason);
                }
                break;
            }
        }
        if (!answered) {
            fail("1 hang", QString("prompt %1 (kind %2) cannot be answered by any legal choice")
                               .arg(prompt.prompt_id())
                               .arg(int(prompt.kind())));
        }
    }
}

QList<Sim::Source> Sim::sourcesOf(int me) const
{
    QList<Source> out;
    for (Server_Card *card : zone(me, ZoneNames::TABLE)->getCards()) {
        if (card->getTapped() || card->getFaceDown() || card->isOfferedTrigger()) {
            continue;
        }
        const CardFacts f = facts.value(card->getName());
        if (f.produces.isEmpty()) {
            continue;
        }
        if (f.isCreature && card->getSummoningSick()) {
            continue;
        }
        out.append({card->getId(), f.produces});
    }
    return out;
}

bool Sim::planMana(const CardFacts &f, QList<Source> sources, Plan &plan) const
{
    for (const QChar sym : f.colored) {
        int pick = -1;
        for (int i = 0; i < sources.size() && pick < 0; ++i) {
            if (sources[i].produces == QString(sym)) {
                pick = i;
            }
        }
        for (int i = 0; i < sources.size() && pick < 0; ++i) {
            if (sources[i].produces.size() > 1 && sources[i].produces != "Any" && sources[i].produces.contains(sym)) {
                pick = i; // a Combo source that can add this colour
            }
        }
        for (int i = 0; i < sources.size() && pick < 0; ++i) {
            if (sources[i].produces == "Any") {
                pick = i;
            }
        }
        if (pick < 0) {
            return false;
        }
        plan.taps << sources[pick];
        plan.letters << QString(sym);
        sources.removeAt(pick);
    }
    if (sources.size() < f.generic) {
        return false;
    }
    for (int i = 0; i < f.generic; ++i) {
        plan.taps << sources[i];
        plan.letters << (sources[i].produces == "Any" ? QString("G") : sources[i].produces.left(1));
    }
    return true;
}

GameCommand Sim::moveCmd(int me, const char *from, const char *to, int cardId, const QString &face)
{
    GameCommand c;
    auto *cmd = c.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[me]->getPlayerId());
    cmd->set_start_zone(from);
    CardToMove *item = cmd->mutable_cards_to_move()->add_card();
    item->set_card_id(cardId);
    if (!face.isEmpty()) {
        item->set_active_face(face.toStdString());
    }
    cmd->set_target_player_id(players[me]->getPlayerId());
    cmd->set_target_zone(to);
    cmd->set_x(0);
    cmd->set_y(0);
    return c;
}

void Sim::mainPhase(int me)
{
    // One land per turn, then cast what the mana allows, biggest first.
    bool landPlayed = false;
    for (int round = 0; round < 12 && !failed && !players[me]->getConceded(); ++round) {
        Server_Card *land = nullptr;
        Server_Card *spell = nullptr;
        for (Server_Card *card : zone(me, ZoneNames::HAND)->getCards()) {
            const CardFacts f = facts.value(card->getName());
            if (f.isLand) {
                if (!land && !landPlayed) {
                    land = card;
                }
                continue;
            }
            if (!plannable(f) || !castableNow(me, card, f)) {
                continue;
            }
            if (adversarial() && f.isInstant && !skipped.contains(card->getId()) && coin(60)) {
                skipped.insert(card->getId()); // held back to answer on someone else's priority
                continue;
            }
            const bool sorcerySpeed = f.isCreature;
            (void)sorcerySpeed;
            if (!spell || f.cmc() > facts.value(spell->getName()).cmc()) {
                spell = card;
            }
        }
        if (land) {
            landPlayed = true;
            if (send(me, moveCmd(me, ZoneNames::HAND, ZoneNames::TABLE, land->getId()),
                     "play land " + land->getName()) != Response::RespOk) {
                ++result.manaFailures;
            }
            continue;
        }
        if (!spell) {
            break;
        }
        if (!cast(me, spell)) {
            // Leave it in hand for good this turn: mark by moving on to the next-best card.
            skipped.insert(spell->getId());
        }
        answerPrompts();
    }
    skipped.clear();
}

bool Sim::clearRefusedStack()
{
    bool empty = true;
    for (int p = 0; p < SEATS; ++p) {
        Server_CardZone *st = zone(p, ZoneNames::STACK);
        if (!st) {
            continue;
        }
        const auto cards = st->getCards();
        for (Server_Card *sc : cards) {
            if (refusedStack.contains(sc->getId())) {
                send(p, moveCmd(p, ZoneNames::STACK, ZoneNames::GRAVE, sc->getId()),
                     "by hand: " + sc->getName() + " off the stack");
            }
        }
        empty = empty && st->getCards().isEmpty();
    }
    return empty;
}

bool Sim::plannable(const CardFacts &f) const
{
    return f.castable && (f.xCount == 0 || adversarial());
}

void Sim::respondWithInstants(int active, int depth)
{
    if (depth >= 2) {
        return;
    }
    for (int i = 1; i < SEATS && !failed; ++i) {
        const int s = (active + i) % SEATS;
        if (players[s]->getConceded() || !coin(30)) {
            continue;
        }
        for (Server_Card *card : zone(s, ZoneNames::HAND)->getCards()) {
            const CardFacts f = facts.value(card->getName());
            if (f.isInstant && !f.isLand && plannable(f) && castableNow(s, card, f)) {
                ++result.cardsCastAdversarial;
                if (!cast(s, card, depth + 1)) {
                    skipped.insert(card->getId());
                }
                answerPrompts();
                skipped.remove(card->getId());
                break;
            }
        }
    }
}

bool Sim::castableNow(int me, Server_Card *card, const CardFacts &f)
{
    if (skipped.contains(card->getId())) {
        return false;
    }
    Plan plan;
    return planMana(f, sourcesOf(me), plan);
}

bool Sim::scriptPaysX(const QString &name) const
{
    return readFile(opt.cards + "/" + scriptFile(name)).contains("Count$xPaid");
}

QString Sim::abilityLine(const QString &name, const QString &cost) const
{
    for (const QString &line : readFile(opt.cards + "/" + scriptFile(name)).split('\n')) {
        if (line.startsWith("A:AB$") && (line.contains("Cost$ " + cost + " |") || line.endsWith("Cost$ " + cost))) {
            return line;
        }
    }
    return {};
}

QString Sim::lineParam(const QString &line, const QString &key)
{
    for (const QString &part : line.split('|')) {
        const QString t = part.trimmed();
        if (t.startsWith(key + "$ ")) {
            return t.mid(key.size() + 2).trimmed();
        }
    }
    return {};
}

bool Sim::cast(int me, Server_Card *card, int depth)
{
    const QString name = card->getName();
    CardFacts f = facts.value(name);
    const int cardId = card->getId();
    // Adversarial X: either 0 or as much as the sources allow.
    int xValue = 0;
    if (f.xCount > 0) {
        const int spare = qMax(0, int(sourcesOf(me).size()) - f.cmc());
        xValue = coin() ? 0 : spare / f.xCount;
        if (!opt.probeCard.isEmpty()) {
            xValue =
                qMin(xValue, 2); // a card probe: a big X taps every land (3 commands each) and blows the phase budget
        }
        f.generic += xValue * f.xCount;
    }

    // Discovery: what does the server think of this card?
    GameCommand support;
    support.MutableExtension(Command_QueryCardSupport::ext)->set_card_name(name.toStdString());
    send(me, support, "query support " + name);
    if (auto *re = dynamic_cast<Response_CardSupport *>(lastRc->getResponseExtension())) {
        if (re->status() == Response_CardSupport::NO_SCRIPT) {
            castWhy = "no_script";
            return false;
        }
    }

    Plan plan;
    if (!planMana(f, sourcesOf(me), plan)) {
        castWhy = "mana_plan";
        return false;
    }
    // A sorcery needs an empty stack (and its controller's main phase); the server refuses the payment, so
    // casting it anyway only burns the phase budget on take-backs. Every seat has its own stack zone.
    bool stackEmpty = true;
    for (int p = 0; p < SEATS; ++p) {
        const Server_CardZone *stackZone = zone(p, ZoneNames::STACK);
        if (stackZone && !stackZone->getCards().isEmpty()) {
            stackEmpty = false;
        }
    }
    if (!f.isInstant && !stackEmpty && !(refusedStack.size() > 0 && clearRefusedStack())) {
        castWhy = "stack_busy";
        return false;
    }
    if (send(me, moveCmd(me, ZoneNames::HAND, ZoneNames::STACK, cardId), "cast " + name) != Response::RespOk) {
        castWhy = "cast_refused";
        return false;
    }
    // A modal spell (or any other cast-time choice) asks before it can be paid.
    answerPrompts();
    if (failed) {
        return false;
    }
    // Targets, if the spell has them.
    if (f.hasTargets) {
        GameCommand query;
        auto *q = query.MutableExtension(Command_QueryValidTargets::ext);
        q->set_card_id(cardId);
        q->set_zone(ZoneNames::STACK);
        send(me, query, "query targets " + name);
        const auto *re = dynamic_cast<Response_ValidTargets *>(lastRc->getResponseExtension());
        // One arrow per targeting link, in link order (slot 0 mirrors the top-level lists).
        struct Cand
        {
            int player;
            int card;
            QString zone;
        };
        struct Slot
        {
            QList<int> players;
            QList<Cand> cards;
            bool unique;
            int minT;
            int maxT;
            bool dup;
        };
        QList<Slot> tgtSlots;
        const bool targetsUnsupported =
            re && re->status() ==
                      Response_ValidTargets::UNSUPPORTED; // the server says it cannot tell (several modes: cleave)
        const QString unsupportedWhy = targetsUnsupported ? QString::fromStdString(re->reason())
                                                          : QString(); // before the next send replaces the response
        if (re && re->status() == Response_ValidTargets::OK) {
            auto addSlot = [&](const auto &pids, const auto &cardRefs, int minT, int maxT, bool unique, bool dup) {
                Slot sl{{}, {}, unique, minT, maxT, dup};
                for (int pid : pids) {
                    sl.players.append(pid);
                }
                for (const auto &lc : cardRefs) {
                    sl.cards.append({int(lc.player_id()), int(lc.card_id()), QString::fromStdString(lc.zone())});
                }
                tgtSlots.append(sl);
            };
            if (re->target_slots_size() > 0) {
                for (const auto &ts : re->target_slots()) {
                    addSlot(ts.legal_player_ids(), ts.legal_cards(), ts.min_targets(), ts.max_targets(),
                            ts.target_unique(), ts.allow_duplicate_targets());
                }
            } else {
                addSlot(re->legal_player_ids(), re->legal_cards(), re->min_targets(), re->max_targets(), false,
                        re->allow_duplicate_targets());
            }
        }
        QList<Cand> chosen;
        for (int si = 0; si < tgtSlots.size(); ++si) {
            const Slot &sl = tgtSlots[si];
            auto taken = [&](const Cand &c) {
                if (!sl.unique) {
                    return false;
                }
                for (const Cand &o : chosen) {
                    if (o.card == c.card && o.player == c.player && o.zone == c.zone) {
                        return true;
                    }
                }
                return false;
            };
            QList<int> pids;
            for (int pid : sl.players) {
                const int seat = seatByPlayerId(pid);
                if (seat >= 0 && !players[seat]->getConceded() && !taken({pid, -1, QString()})) {
                    pids.append(pid);
                }
            }
            QList<Cand> cards;
            for (const Cand &c : sl.cards) {
                if (!taken(c)) {
                    cards.append(c);
                }
            }
            // Candidates in the order the bot prefers them.
            QList<Cand> cands;
            if (adversarial()) {
                // Odd target: any legal player (self included) or card, in a random order.
                for (int pid : pids) {
                    cands.append({pid, -1, QString()});
                }
                cands.append(cards);
                for (int k = int(cands.size()) - 1; k > 0; --k) {
                    cands.swapItemsAt(k, pickIndex(k + 1));
                }
            } else {
                // A later link's player: the controller of an earlier link's card (the two links interact there).
                for (const Cand &o : chosen) {
                    if (si > 0 && o.card >= 0 && pids.contains(o.player) && cands.isEmpty()) {
                        cands.append({o.player, -1, QString()});
                    }
                }
                // Legal opponents, then legal cards, then the remaining players.
                for (int pid : pids) {
                    if (pid != players[me]->getPlayerId()) {
                        cands.append({pid, -1, QString()});
                    }
                }
                cands.append(cards);
                for (int pid : pids) {
                    cands.append({pid, -1, QString()});
                }
            }
            // One arrow per target the slot takes (its minimum, at least one; random up to the maximum when
            // adversarial): "target creatures", "two target players", "X target creatures", divided damage.
            int want = qMax(1, sl.minT);
            if (f.xTargets && si == 0) {
                want = qMax(want, xValue); // the query is asked before X is paid: the slot's own minimum is 1
            }
            if (adversarial() && sl.maxT > want) {
                want += pickIndex(qMin(sl.maxT, 6) - want + 1);
            }
            QList<Cand> picks;
            auto samePick = [](const Cand &x, const Cand &y) {
                return x.player == y.player && x.card == y.card && x.zone == y.zone;
            };
            if (f.sameCtrl &&
                want > 1) { // the controller with the most legal cards first, so pass 0 finds enough of them
                QMap<int, int> perCtrl;
                for (const Cand &c : cands) {
                    if (c.card >= 0) {
                        ++perCtrl[c.player];
                    }
                }
                std::stable_sort(cands.begin(), cands.end(), [&](const Cand &x, const Cand &y) {
                    return (x.card >= 0 ? perCtrl.value(x.player) : 0) > (y.card >= 0 ? perCtrl.value(y.player) : 0);
                });
            }
            for (int pass = 0; pass < 2 && picks.size() < want; ++pass) {
                if (pass == 0 && f.diffCtrl) { // each pick under a different controller
                    QSet<int> used;
                    for (const Cand &c : cands) {
                        if (picks.size() < want && c.card >= 0 && !used.contains(c.player)) {
                            used.insert(c.player);
                            picks.append(c);
                        }
                    }
                }
                for (const Cand &c : cands) {
                    if (picks.size() >= want) {
                        break;
                    }
                    // First pass: cards that share the first pick's controller ("with the same controller").
                    if (pass == 0 && !picks.isEmpty() && picks[0].card >= 0 && c.player != picks[0].player) {
                        continue;
                    }
                    bool dupe = false;
                    for (const Cand &o : picks) {
                        dupe = dupe || samePick(o, c);
                    }
                    if (!dupe) {
                        picks.append(c);
                    }
                }
            }
            if (sl.dup) {
                while (!picks.isEmpty() && picks.size() < want) {
                    picks.append(picks[0]);
                }
            }
            if (picks.isEmpty() || (si == 0 && picks.size() < qMax(sl.minT, f.xTargets ? xValue : 0))) {
                if (si == 0) {
                    send(me, moveCmd(me, ZoneNames::STACK, ZoneNames::HAND, cardId),
                         "no legal target, take back " + name);
                    castWhy = "no_target";
                    return false;
                }
                if (sl.minT == 0) {
                    continue;
                }
                break; // a later link has nothing legal: the server's refusal is the finding
            }
            for (const Cand &pick : picks) {
                chosen.append(pick);
                GameCommand arrow;
                auto *a = arrow.MutableExtension(Command_CreateArrow::ext);
                a->set_start_player_id(players[me]->getPlayerId());
                a->set_start_zone(ZoneNames::STACK);
                a->set_start_card_id(cardId);
                a->set_target_player_id(pick.player);
                if (pick.card >= 0) {
                    a->set_target_zone(pick.zone.toStdString());
                    a->set_target_card_id(pick.card);
                }
                a->mutable_arrow_color()->set_r(255);
                send(me, arrow, "arrow for " + name);
            }
        }
        if (tgtSlots.isEmpty() && !f.subTargets) { // a sub or mode may have no target to ask for
            send(me, moveCmd(me, ZoneNames::STACK, ZoneNames::HAND, cardId), "no legal target, take back " + name);
            castWhy = targetsUnsupported ? "targets_unsupported: " + unsupportedWhy : "no_target";
            return false;
        }
    }

    // Strict mana: tap each source with Command_TapForMana, then pay with Command_PayCost.
    ServerInfo_ManaPool payment;
    int tapped = 0;
    bool tapsOk = true;
    for (int i = 0; i < plan.taps.size(); ++i) {
        GameCommand tap;
        auto *t = tap.MutableExtension(Command_TapForMana::ext);
        t->set_card_id(plan.taps[i].id);
        t->set_ability_index(0);
        if (plan.taps[i].produces == "Any" || plan.taps[i].produces.size() > 1) { // Any or Combo: say which colour
            t->add_choice(plan.letters[i].toStdString());
        }
        ++result.manaTaps;
        const bool probeTap = sampleProbe();
        Dump preTap;
        if (probeTap) {
            preTap = dumpState();
        }
        const int poolBeforeTap = poolTotal(me);
        if (send(me, tap, "tap for " + plan.letters[i]) != Response::RespOk) {
            tapsOk = false;
            ++result.manaFailures;
            ++result.tapRefused;
            const QString line = QString("MANA_REFUSED: code %1, %2 tapping #%3 for %4 (%5)")
                                     .arg(int(lastCode))
                                     .arg(seatName(me))
                                     .arg(plan.taps[i].id)
                                     .arg(plan.letters[i], name);
            notes << line;
            result.refusals << line;
            break;
        }
        result.manaProduced += qMax(0, poolTotal(me) - poolBeforeTap);
        if (probeTap) {
            probeMana(me, tap, QString("%1 for %2").arg(name, plan.letters[i]), preTap);
            if (failed) {
                return false;
            }
        }
        ++tapped;
        const QString l = plan.letters[i];
        if (l == "W") {
            payment.set_w(payment.w() + 1);
        } else if (l == "U") {
            payment.set_u(payment.u() + 1);
        } else if (l == "B") {
            payment.set_b(payment.b() + 1);
        } else if (l == "R") {
            payment.set_r(payment.r() + 1);
        } else if (l == "G") {
            payment.set_g(payment.g() + 1);
        } else {
            payment.set_c(payment.c() + 1);
        }
    }
    bool paid = false;
    if (tapsOk) {
        GameCommand pay;
        auto *p = pay.MutableExtension(Command_PayCost::ext);
        p->set_card_id(cardId);
        *p->mutable_payment() = payment;
        if (!opt.probeCard.isEmpty() && name == opt.probeCard &&
            QRegularExpression("(?:^|\\n)K:(?:Multi)?[Kk]icker")
                .match(readFile(opt.cards + "/" + scriptFile(name)))
                .hasMatch()) {
            p->set_kicks(0); // cast unkicked: without a count the server leaves "was it kicked" unknown and the
                             // spell resolves by hand
        }
        if (f.xCount > 0) {
            p->set_x(xValue);
        } else if (!opt.probeCard.isEmpty() && scriptPaysX(name)) {
            p->set_x(1); // X only in a Cost$ part (PayLife<X>) or an SVar: the client still names X in Pay Cost
        }
        const int poolBeforePay = poolTotal(me);
        paid = send(me, pay, "pay " + name) == Response::RespOk;
        bool paidByPrompt = false;
        // A pick cost (sacrifice, discard...) answers paid=false and opens a prompt for the spell: answer it, then pay
        // again.
        for (int again = 0; again < 3 && paid && !failed; ++again) {
            const auto *pre = dynamic_cast<Response_PayCost *>(lastRc->getResponseExtension());
            if (pre && pre->paid()) {
                break;
            }
            const Event_GameStateChanged snap = SimGameAccess::snapshot(game, players[viewerSeat()], true);
            if (!snap.has_pending_prompt() || int(snap.pending_prompt().source_card_id()) != cardId) {
                break;
            }
            promptsAccepted = promptsRejected = 0;
            answerPrompts();
            if (promptsAccepted == 0 || promptsRejected > 0) {
                break; // the server did not take the answer: the cost is not paid (the cancel or refusal is the
                       // finding, below)
            }
            // The answer finishes the payment on the server (a second PayCost is refused as "already paid for"):
            // the spell staying on the stack with the prompt gone is the paid state.
            const Event_GameStateChanged after = SimGameAccess::snapshot(game, players[viewerSeat()], true);
            if (!after.has_pending_prompt() && zone(me, ZoneNames::STACK) &&
                zone(me, ZoneNames::STACK)->getCard(cardId)) {
                paidByPrompt = true;
                result.manaSpent += qMax(0, poolBeforePay - poolTotal(me));
                break;
            }
            paid = send(me, pay, "pay " + name + " again after its cost prompt") == Response::RespOk;
        }
        if (paidByPrompt) {
            paid = true;
        } else if (paid) {
            const auto *re = dynamic_cast<Response_PayCost *>(lastRc->getResponseExtension());
            paid = re && re->paid();
            if (!paid) {
                ++result.manaFailures;
                ++result.payRefused;
                QStringList issues;
                if (re) {
                    for (const std::string &issue : re->issues()) {
                        issues << QString::fromStdString(issue);
                    }
                }
                const QString line = QString("PAY_NOT_PAID: %1 status %2%3")
                                         .arg(name)
                                         .arg(re ? int(re->status()) : -1)
                                         .arg(issues.isEmpty() ? "" : ": " + issues.join("; "));
                notes << line;
                result.refusals << line;
            } else {
                result.manaSpent += qMax(0, poolBeforePay - poolTotal(me));
            }
        } else {
            ++result.payRefused;
            QString why;
            if (const auto *re = dynamic_cast<Response_PayCost *>(lastRc->getResponseExtension())) {
                QStringList issues;
                for (const std::string &issue : re->issues()) {
                    issues << QString::fromStdString(issue);
                }
                why = issues.join(QLatin1String("; "));
            }
            result.refusals << QString("PAY_REFUSED: %1 code %2 %3").arg(name).arg(int(lastCode)).arg(why);
        }
    }
    if (!paid) {
        for (int i = 0; i < tapped; ++i) {
            GameCommand undo;
            undo.MutableExtension(Command_UndoMana::ext);
            send(me, undo, "undo mana");
        }
        send(me, moveCmd(me, ZoneNames::STACK, ZoneNames::HAND, cardId), "take back " + name);
        castWhy = "unpaid";
        return false;
    }
    ++result.spellsCast;
    if (adversarial()) {
        respondWithInstants(me, depth); // priority passes to every opponent before the spell resolves
    }
    if (!holdOnStack) {
        resolveStack();
    }
    return true;
}

int Sim::seatByPlayerId(int pid) const
{
    for (int i = 0; i < SEATS; ++i) {
        if (players[i]->getPlayerId() == pid) {
            return i;
        }
    }
    return -1;
}

bool Sim::drawArrowsFor(int seat, int stackId)
{
    noLegalTarget = false;
    GameCommand query;
    auto *q = query.MutableExtension(Command_QueryValidTargets::ext);
    q->set_card_id(stackId);
    q->set_zone(ZoneNames::STACK);
    send(seat, query, "query targets of the stack object");
    const auto *re = dynamic_cast<Response_ValidTargets *>(lastRc->getResponseExtension());
    if (!re || re->status() != Response_ValidTargets::OK) {
        return false;
    }
    QList<QPair<int, int>> picks; // (player id, card id or -1)
    QList<QString> zones;
    for (const auto &lc : re->legal_cards()) {
        if (int(lc.player_id()) != players[seat]->getPlayerId()) {
            picks << qMakePair(int(lc.player_id()), int(lc.card_id()));
            zones << QString::fromStdString(lc.zone());
        }
    }
    for (const auto &lc : re->legal_cards()) {
        if (int(lc.player_id()) == players[seat]->getPlayerId()) {
            picks << qMakePair(int(lc.player_id()), int(lc.card_id()));
            zones << QString::fromStdString(lc.zone());
        }
    }
    for (int pid : re->legal_player_ids()) {
        picks << qMakePair(pid, -1);
        zones << QString();
    }
    noLegalTarget = picks.isEmpty();
    const int want = qMax(1, int(re->min_targets()));
    for (int i = 0; i < picks.size() && i < want; ++i) {
        GameCommand arrow;
        auto *a = arrow.MutableExtension(Command_CreateArrow::ext);
        a->set_start_player_id(players[seat]->getPlayerId());
        a->set_start_zone(ZoneNames::STACK);
        a->set_start_card_id(stackId);
        a->set_target_player_id(picks[i].first);
        if (picks[i].second >= 0) {
            a->set_target_zone(zones[i].toStdString());
            a->set_target_card_id(picks[i].second);
        }
        a->mutable_arrow_color()->set_r(255);
        arrowFromServerList = true;
        send(seat, arrow, "arrow for the stack object");
    }
    return !picks.isEmpty();
}

void Sim::resolveStack()
{
    for (int guard = 0; guard < 24 && !failed; ++guard) {
        answerPrompts();
        noteWatchedItems();
        Server_Card *top = nullptr;
        int topSeat = -1;
        const Event_GameStateChanged snap = SimGameAccess::snapshot(game, players[viewerSeat()], true);
        if (snap.stack_order_size() > 0) {
            const StackEntry &e = snap.stack_order(snap.stack_order_size() - 1);
            topSeat = seatByPlayerId(e.player_id());
            if (topSeat >= 0 && zone(topSeat, ZoneNames::STACK)) {
                top = zone(topSeat, ZoneNames::STACK)->getCard(e.card_id());
            }
        }
        if (!top) {
            // Fall back to any card left on any stack.
            for (int i = 0; i < SEATS && !top; ++i) {
                if (!zone(i, ZoneNames::STACK)) {
                    continue;
                }
                const auto cards = zone(i, ZoneNames::STACK)->getCards();
                if (!cards.isEmpty()) {
                    top = cards.last();
                    topSeat = i;
                }
            }
        }
        if (!top) {
            return;
        }
        if (refusedStack.contains(top->getId())) {
            return; // the server said to resolve it by hand
        }
        GameCommand resolve;
        resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(top->getId());
        resolvingId = top->getId();
        const QString name = top->getName();
        const bool probe = sampleProbe() && (opt.probeCard.isEmpty() || resolveProbeBudget-- > 0);
        Dump pre;
        const quint64 rngBefore = seededRng.calls;
        const int promptsBefore = promptsAnswered;
        ServerInfo_Card topInfo;
        top->getInfo(&topInfo);
        if (probe) {
            pre = dumpState();
        }
        noLegalTarget = false;
        Response::ResponseCode resolveCode = send(topSeat, resolve, "resolve " + name);
        if (resolveCode != Response::RespOk && lastRefusalReason.contains("draw an arrow") &&
            drawArrowsFor(topSeat, top->getId())) {
            if (probe) {
                // The arrows are the player's choice before the resolve, not part of it: an undo back past their "Draw
                // arrow" records would leave the redo with no target.
                pre = dumpState();
            }
            resolveCode = send(topSeat, resolve,
                               "resolve " + name + " (arrow drawn)"); // the target a player would have pointed at
        }
        if (resolveCode != Response::RespOk && noLegalTarget && topInfo.ability_token()) {
            // An ability whose only targets are gone (a red spell Tidal Control already countered): the probe's setup
            // ran out of targets, the server is right to refuse it.
            notes << QString("NO_TARGET: %1").arg(name);
            refusedStack.insert(top->getId());
            return;
        }
        if (resolveCode != Response::RespOk) {
            notes << QString("RESOLVE_REFUSED: %1 code %2%3")
                         .arg(name)
                         .arg(int(lastCode))
                         .arg(lastRefusalReason.isEmpty() ? QString(": no reason sent") : ": " + lastRefusalReason);
            refusedStack.insert(top->getId());
            return;
        }
        if (probe) {
            probeResolve(topSeat, resolve, name, pre, rngBefore, promptsBefore, false,
                         topInfo.ability_token() ? int(topInfo.ability_source_id()) : -1, int(topInfo.ability_index()));
        }
    }
}

void Sim::combat(int me)
{
    QList<int> opponents;
    for (int i = 1; i < SEATS; ++i) {
        const int s = (me + i) % SEATS;
        if (!players[s]->getConceded()) {
            opponents << s;
        }
    }
    if (opponents.isEmpty()) {
        return;
    }
    newPhase(DECLARE_ATTACKERS);
    int next = 0;
    std::set<int> attacked;           // in seat order: a seed replays the same game
    QList<QPair<int, int>> attackers; // (defender seat, attacker card id)
    // A copy: getCards() is the zone's live list, which every command below may change or reallocate.
    const QList<Server_Card *> myPermanents = zone(me, ZoneNames::TABLE)->getCards();
    for (Server_Card *card : myPermanents) {
        if (!zone(me, ZoneNames::TABLE) || !zone(me, ZoneNames::TABLE)->getCards().contains(card)) {
            continue; // it left the battlefield (and may be gone) since the copy
        }
        const CardFacts f = facts.value(card->getName());
        if (!f.isCreature || card->getTapped() || card->getSummoningSick()) {
            continue;
        }
        if (adversarial() && coin(35)) {
            continue; // holds this one back: attacks are split between some creatures and some opponents
        }
        const int defender =
            adversarial() ? opponents[pickIndex(int(opponents.size()))] : opponents[next++ % opponents.size()];
        GameCommand c;
        auto *cmd = c.MutableExtension(Command_DeclareAttacker::ext);
        cmd->set_card_id(card->getId());
        cmd->set_defender_player_id(players[defender]->getPlayerId());
        cmd->set_defender_card_id(-1);
        if (send(me, c, QString("attack %1 -> %2").arg(card->getName(), seatName(defender))) == Response::RespOk) {
            attacked.insert(defender);
            attackers << qMakePair(defender, card->getId());
            ++result.attacks;
        }
    }
    if (attacked.empty()) {
        return;
    }
    GameCommand confirm;
    auto *cc = confirm.MutableExtension(Command_ConfirmCombat::ext);
    cc->set_step(Command_ConfirmCombat::ATTACKERS);
    cc->set_unconfirm(false);
    send(me, confirm, "confirm attackers");
    newPhase(DECLARE_BLOCKERS);
    for (int defender : attacked) {
        if (adversarial()) {
            // Odd blocks: each untapped creature of the defender blocks a random attacker aimed at it, or not.
            QList<int> mine;
            for (const auto &a : attackers) {
                if (a.first == defender) {
                    mine << a.second;
                }
            }
            const QList<Server_Card *> theirPermanents = zone(defender, ZoneNames::TABLE)->getCards();
            for (Server_Card *blocker : theirPermanents) {
                if (!zone(defender, ZoneNames::TABLE) ||
                    !zone(defender, ZoneNames::TABLE)->getCards().contains(blocker)) {
                    continue;
                }
                if (!facts.value(blocker->getName()).isCreature || blocker->getTapped() || mine.isEmpty() || coin(50)) {
                    continue;
                }
                GameCommand b;
                auto *bc = b.MutableExtension(Command_DeclareBlocker::ext);
                bc->set_card_id(blocker->getId());
                bc->set_attacker_player_id(players[me]->getPlayerId());
                bc->set_attacker_card_id(mine[pickIndex(int(mine.size()))]);
                send(defender, b, "adversarial block with " + blocker->getName());
            }
        }
        GameCommand blocks; // first legal choice: no blocks
        auto *bc = blocks.MutableExtension(Command_ConfirmCombat::ext);
        bc->set_step(Command_ConfirmCombat::BLOCKERS);
        bc->set_unconfirm(false);
        send(defender, blocks, "no blocks");
    }
    newPhase(COMBAT_DAMAGE);
    GameCommand damage;
    damage.MutableExtension(Command_DealCombatDamage::ext);
    const bool probe = sampleProbe();
    Dump pre;
    const quint64 rngBefore = seededRng.calls;
    const int promptsBefore = promptsAnswered;
    if (probe) {
        pre = dumpState();
    }
    if (send(me, damage, "combat damage") == Response::RespOk && probe) {
        probeResolve(me, damage, "combat damage", pre, rngBefore, promptsBefore, true);
    }
    answerPrompts();
    resolveStack();
}

void Sim::checkInvariants(bool parity)
{
    if (opt.invariants == "every") {
        runInvariants(parity);
    }
}

void Sim::checkpoint(bool endOfGame)
{
    if (opt.invariants == "every") {
        if (endOfGame) {
            runInvariants(true);
        }
    } else if (opt.invariants == "turn" || endOfGame) {
        runInvariants(true);
    }
}

void Sim::runInvariants(bool parity)
{
    if (failed || !game || !game->getGameStarted()) {
        return;
    }
    ++result.invariantChecks;
    static const bool trace = qEnvironmentVariableIsSet("SIM_TRACE");
    if (trace) {
        std::cerr << "inv2" << std::endl;
    }
    checkConservation();
    if (trace) {
        std::cerr << "inv3" << std::endl;
    }
    checkLifecycle();
    if (parity) {
        ++result.parityChecks;
        if (trace) {
            std::cerr << "inv4" << std::endl;
        }
        checkParity();
    }
}

bool Sim::ephemeral(const Server_Card *card)
{
    return gameinv::ephemeral(card);
}

bool Sim::failViolation(const QString &violation)
{
    if (violation.isEmpty()) {
        return false;
    }
    fail(violation.section('|', 0, 0), violation.section('|', 1));
    return true;
}

QString Sim::conservationDiff(int seat) const
{
    QMap<QString, int> have;
    QStringList extras;
    const auto owned = gameinv::ownedCards(players, SEATS, seat);
    for (const auto &entry : owned) {
        ++have[entry.first->getName()];
    }
    QMap<QString, int> want = decks[seat].counts;
    QStringList missing;
    for (auto it = want.begin(); it != want.end(); ++it) {
        for (int k = have.value(it.key()); k < it.value(); ++k) {
            QString where;
            for (int o = 0; o < SEATS && where.isEmpty(); ++o) {
                for (Server_CardZone *z : players[o]->getZones()) {
                    for (Server_Card *card : z->getCards()) {
                        if (card->getName() == it.key() && o != seat) {
                            where = QString(" (now %1.%2)").arg(QChar('A' + o)).arg(z->getName());
                        }
                    }
                }
            }
            missing << it.key() + where;
        }
    }
    for (auto it = have.begin(); it != have.end(); ++it) {
        for (int k = want.value(it.key()); k < it.value(); ++k) {
            QString zoneName;
            for (const auto &entry : owned) {
                if (entry.first->getName() == it.key()) {
                    zoneName = entry.second->getName();
                }
            }
            extras << QString("%1 in %2.%3").arg(it.key(), QChar('A' + seat)).arg(zoneName);
        }
    }
    QStringList parts;
    if (!missing.isEmpty()) {
        parts << "missing " + missing.join(", ");
    }
    if (!extras.isEmpty()) {
        parts << "extra " + extras.join(", ");
    }
    return parts.isEmpty() ? QString("same names, different count") : parts.join("; ");
}

void Sim::checkConservation()
{
    if (failViolation(gameinv::pointerViolation(players, SEATS))) {
        return;
    }
    for (int i = 0; i < SEATS && !failed; ++i) {
        if (players[i]->getConceded()) {
            continue;
        }
        const int count = gameinv::cardCount(players, SEATS, i);
        if (count != initialCards[i]) {
            fail("2 card conservation", QString("seat %1: %2 (%3 non-token cards, started with %4)\n%5")
                                            .arg(seatName(i), conservationDiff(i))
                                            .arg(count)
                                            .arg(initialCards[i])
                                            .arg(board()));
            return;
        }
    }
}

void Sim::checkLifecycle()
{
    failViolation(gameinv::lifecycleViolation(players, SEATS, exileCounterTypes));
}

void Sim::checkParity()
{
    QSet<int> livePlayers;
    for (int i = 0; i < SEATS; ++i) {
        livePlayers.insert(players[i]->getPlayerId());
    }
    for (int viewer = 0; viewer < SEATS && !failed; ++viewer) {
        if (players[viewer]->getConceded()) {
            continue;
        }
        const Event_GameStateChanged snap = SimGameAccess::snapshot(game, players[viewer], false);
        // Opened after the snapshot, which had its own: the live cards are worked out again, once per viewer.
        const serverrules::BoardEvalScope evalScope(game, server.library);
        for (const ServerInfo_Player &sp : snap.player_list()) {
            const int seat = seatByPlayerId(sp.properties().player_id());
            if (seat < 0) {
                continue;
            }
            for (const ServerInfo_Zone &sz : sp.zone_list()) {
                const bool hidden = QString::fromStdString(sz.name()) == ZoneNames::HAND ||
                                    QString::fromStdString(sz.name()) == ZoneNames::DECK;
                if (hidden && seat != viewer) {
                    for (const ServerInfo_Card &c : sz.card_list()) {
                        if (!c.name().empty() || !c.active_face().empty()) {
                            fail("4 snapshot privacy", QString("seat %1's snapshot shows '%2' in %3's %4")
                                                           .arg(seatName(viewer), QString::fromStdString(c.name()),
                                                                seatName(seat), QString::fromStdString(sz.name())));
                            return;
                        }
                    }
                }
                if (QString::fromStdString(sz.name()) != ZoneNames::TABLE || players[seat]->getConceded()) {
                    continue;
                }
                for (const ServerInfo_Card &c : sz.card_list()) {
                    Server_Card *live = zone(seat, ZoneNames::TABLE)->getCard(c.id());
                    if (!live) {
                        fail("4 snapshot parity", QString("snapshot has card id %1 on %2's table that does not exist")
                                                      .arg(c.id())
                                                      .arg(seatName(seat)));
                        return;
                    }
                    ServerInfo_Card expect;
                    live->getInfo(&expect);
                    if (c.tapped() != expect.tapped() || c.damage() != expect.damage() ||
                        c.counter_list_size() != expect.counter_list_size() ||
                        c.active_face() != expect.active_face() || c.copy_of() != expect.copy_of() ||
                        c.summoning_sick() != expect.summoning_sick() || c.eot_buffs() != expect.eot_buffs() ||
                        c.ability_token() != expect.ability_token() ||
                        c.ability_source_id() != expect.ability_source_id() || c.tapped() != live->getTapped() ||
                        c.damage() != live->getDamage()) {
                        fail("4 snapshot parity",
                             QString("%1#%2 on %3's table differs between the snapshot and the live card")
                                 .arg(live->getName())
                                 .arg(live->getId())
                                 .arg(seatName(seat)));
                        return;
                    }
                }
            }
        }
        if (snap.has_pending_prompt() && !livePlayers.contains(snap.pending_prompt().responder_player_id())) {
            fail("4 snapshot parity", "pending prompt names a responder that is not a player");
            return;
        }
        for (const auto &attack : snap.combat().attack()) {
            if (!livePlayers.contains(attack.attacker_player_id()) ||
                !livePlayers.contains(attack.defender_player_id())) {
                fail("4 snapshot parity", "combat references a player that does not exist");
                return;
            }
            const int seat = seatByPlayerId(attack.attacker_player_id());
            if (seat >= 0 && !players[seat]->getConceded() && zone(seat, ZoneNames::TABLE) &&
                !zone(seat, ZoneNames::TABLE)->getCard(attack.attacker_card_id())) {
                fail("4 snapshot parity", "combat names an attacker that is not on the battlefield");
                return;
            }
        }
        for (const StackEntry &e : snap.stack_order()) {
            const int seat = seatByPlayerId(e.player_id());
            if (seat < 0 || !zone(seat, ZoneNames::STACK) || !zone(seat, ZoneNames::STACK)->getCard(e.card_id())) {
                fail("4 snapshot parity", "stack order names a card that is not on a stack");
                return;
            }
        }
    }
}

} // namespace sim
