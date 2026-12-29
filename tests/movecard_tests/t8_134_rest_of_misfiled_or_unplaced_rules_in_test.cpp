/** @file t8_134_rest_of_misfiled_or_unplaced_rules_in_test.cpp
 *  @brief t8-134: a granted keyword may be a whole rules sentence, and `Card.without<sentence>` reads it, commas
 *         and all (Musician, whose `Triggers$` runs the sentence). Server scripts are
 *         made-up cards in Forge syntax; the real card is checked when FORGE_CARDSFOLDER is set.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// `RNG_Abstract *rng` is referenced by the linked server library; the test binary provides it.
RNG_Abstract *rng = nullptr;

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kMarker = "At the beginning of your upkeep, destroy this creature unless you pay {1} for each music "
                      "counter on it";

const char *kPiper =
    "Name:Test Piper\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:1/3\n"
    "A:AB$ PutCounter | Cost$ T | ValidTgts$ Creature | CounterType$ MUSIC | CounterNum$ 1 | SubAbility$ Pay\n"
    "SVar:Pay:DB$ Animate | Defined$ Targeted | Duration$ Permanent | Keywords$ At the beginning of your upkeep, "
    "destroy this creature unless you pay {1} for each music counter on it | Triggers$ Trig | "
    "ConditionDefined$ Targeted | ConditionPresent$ Card.withoutAt the beginning of your upkeep, destroy this "
    "creature unless you pay {1} for each music counter on it | ConditionCompare$ GE1\n"
    "SVar:Trig:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ Spite | "
    "Secondary$ True | TriggerDescription$ At the beginning of your upkeep, destroy this creature unless you pay 1 "
    "for each music counter on it.\n"
    "SVar:Spite:DB$ Destroy | Defined$ Self | UnlessCost$ MusicX | UnlessPayer$ You\n"
    "SVar:MusicX:Count$CardCounters.MUSIC\n";

const char *kScripts[][2] = {
    {"piper", kPiper},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Piper", "Test Piper", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8134Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        passAsJudge(command, ges);
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode
    stackArrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    static int countIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    /// Puts @p name on the battlefield outside any command.
    Server_Card *put(Server_Player *player, const QString &name)
    {
        return place(player, name, ZoneNames::TABLE);
    }

    Response::ResponseCode phaseCmd(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        return send(player, command);
    }

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        return send(player, command);
    }

    /// Activates ability 0 of @p source targeting @p target and resolves it.
    void playPiper(Server_Card *source, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(source->getId());
        cmd->set_ability_index(0);
        ASSERT_EQ(send(players[0], command), Response::RespOk);
        ASSERT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
        Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(arrowCmd(players[0], ability, players[0], target), Response::RespOk);
        ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk);
    }

    static int musicOf(const Server_Card *card)
    {
        const int id = card->counterIdForType(QStringLiteral("MUSIC"));
        return id >= 0 ? card->getCounter(id) : 0;
    }

    /// How many buffs on @p card grant the marker keyword.
    int markers(const Server_Card *card) const
    {
        int n = 0;
        for (const auto &buff : game->getEotBuffs()) {
            n += buff.targetCardId == card->getId() && buff.addKeywords.contains(QLatin1String(kMarker)) ? 1 : 0;
        }
        return n;
    }

    /// The upkeep offers on the stack whose source is @p source.
    QList<Server_Card *> offersFrom(const Server_Card *source)
    {
        QList<Server_Card *> result;
        for (Server_Card *offer : offers(players[0])) {
            if (offer->getOfferedTriggerSource() == source) {
                result.append(offer);
            }
        }
        return result;
    }

    /// Passes the turn round the table back to player 0 and moves to their upkeep.
    void toNextUpkeepOfPlayerZero()
    {
        for (int i = 0; i < 3; ++i) {
            ASSERT_EQ(nextTurnCmd(players[game->getActivePlayer()]), Response::RespOk);
        }
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
        ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    }

    static int ageOf(const Server_Card *card)
    {
        const int id = card->counterIdForType(QStringLiteral("AGE"));
        return id >= 0 ? card->getCounter(id) : 0;
    }

    void floatMana(Server_Player *player, QChar letter, int amount)
    {
        const int id = ManaTapper::counterIdFor(player, letter);
        ASSERT_GE(id, 0);
        EXPECT_TRUE(player->getCounters().value(id)->setCount(amount));
    }

    int pool(Server_Player *player, QChar letter)
    {
        return player->getCounters().value(ManaTapper::counterIdFor(player, letter))->getCount();
    }

    /// Answers the pending UnlessPay prompt: option 0 pays, 1 declines.
    void answer(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        ASSERT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
        EXPECT_EQ(pending->responderId, player->getPlayerId());
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        response.add_option(option);
        GameEventStorage ges;
        ResponseContainer rc2(0);
        ASSERT_EQ(player->cmdPromptResponse(response, rc2, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    void undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(player, command), Response::RespOk);
    }

    static bool inZone(Server_Player *player, const char *zoneName, const Server_Card *card)
    {
        return zone(player, zoneName)->getCards().contains(const_cast<Server_Card *>(card));
    }
};

TEST(CumulativeUpkeepParse, ExpandsToAnUpkeepTriggerWithAgeCounterThenSacrificeUnless)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:X\nTypes:Enchantment\nK:Cumulative upkeep:1 U U\nK:Cumulative "
                                                "upkeep:PayLife<2>:Pay 2 life.\nK:Flying\n"));
    ASSERT_EQ(script.faces.size(), 1);
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 2);
    EXPECT_EQ(face.triggers[0].api, QStringLiteral("Phase"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("Phase")), QStringLiteral("Upkeep"));
    EXPECT_EQ(face.triggers[0].param(QStringLiteral("ValidPlayer")), QStringLiteral("You"));
    const rules::ScriptAbility put =
        rules::ScriptAbility::parse(face.svars.value(face.triggers[0].param(QStringLiteral("Execute"))));
    EXPECT_EQ(put.api, QStringLiteral("PutCounter"));
    EXPECT_EQ(put.param(QStringLiteral("CounterType")), QStringLiteral("AGE"));
    const rules::ScriptAbility pay =
        rules::ScriptAbility::parse(face.svars.value(put.param(QStringLiteral("SubAbility"))));
    EXPECT_EQ(pay.api, QStringLiteral("Sacrifice"));
    EXPECT_EQ(pay.param(QStringLiteral("UnlessCost")), QStringLiteral("1 U U"));
    EXPECT_NE(face.triggers[0].param(QStringLiteral("Execute")), face.triggers[1].param(QStringLiteral("Execute")));
    EXPECT_EQ(rules::ScriptAbility::parse(
                  face.svars.value(
                      rules::ScriptAbility::parse(face.svars.value(face.triggers[1].param(QStringLiteral("Execute"))))
                          .param(QStringLiteral("SubAbility"))))
                  .param(QStringLiteral("UnlessCost")),
              QStringLiteral("PayLife<2>"));

    const rules::FaceSupport support = rules::checkSupport(face);
    ASSERT_EQ(support.keywordLines.size(), 3);
    EXPECT_TRUE(support.keywordLines[0].parsed);
    EXPECT_TRUE(support.keywordLines[1].parsed);
    EXPECT_FALSE(support.keywordLines[2].parsed);
    // Both triggers are supported: S3a1 owes a life cost once for each age counter (PayLife<N> x counters).
    QList<rules::AbilitySupport> triggerSupport;
    for (const rules::AbilitySupport &ability : support.abilities) {
        if (ability.source.startsWith(QStringLiteral("T:"))) {
            triggerSupport.append(ability);
        }
    }
    ASSERT_EQ(triggerSupport.size(), 2);
    EXPECT_TRUE(triggerSupport[0].reasons.isEmpty()) << triggerSupport[0].reasons.join(",").toStdString();
    EXPECT_TRUE(triggerSupport[1].reasons.isEmpty()) << triggerSupport[1].reasons.join(",").toStdString();
}

TEST(CumulativeUpkeepParse, PerCounterIsStrippedAndNeedsAManaCostForYou)
{
    using rules::UnlessSpec;
    const auto parse = [](const char *text) { return UnlessSpec::parse(rules::ScriptAbility::parse(text)); };
    UnlessSpec spec =
        parse("DB$ Sacrifice | Defined$ Self | UnlessCost$ 1 G | UnlessPayer$ You | UnlessPerCounter$ AGE");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.perCounter, QStringLiteral("AGE"));
    EXPECT_FALSE(UnlessSpec::stripped(rules::ScriptAbility::parse(
                                          "DB$ Sacrifice | Defined$ Self | UnlessCost$ 1 | UnlessPerCounter$ AGE"))
                     .has(QStringLiteral("UnlessPerCounter")));
    EXPECT_FALSE(
        parse("DB$ Sacrifice | UnlessCost$ 1 | UnlessPayer$ TriggeredPlayer | UnlessPerCounter$ AGE").isSupported());
}

// ---- Parse side -----------------------------------------------------------------------------

QStringList cardReasons(const QString &text)
{
    QStringList out;
    for (const auto &face : rules::CardScript::parse(text).faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        for (const auto &ability : support.abilities) {
            out += ability.reasons;
        }
        out += support.vetoReasons;
        for (const auto &keyword : support.keywordLines) {
            out += keyword.reasons;
        }
    }
    return out;
}

TEST(T8134Support, SentenceKeywordSelectorKeepsItsCommas)
{
    const rules::ValidSelector selector =
        rules::ValidSelector::parse(QStringLiteral("Card.without") + QLatin1String(kMarker));
    EXPECT_EQ(selector.unsupported, QStringList{});
}

TEST(T8134Support, ATrailingAlternativeAfterASentenceKeywordIsRefused)
{
    const QString without = QStringLiteral("Card.without") + QLatin1String(kMarker);
    for (const QString &text :
         {without + QStringLiteral(",Creature"), without + QStringLiteral(", Creature.YouCtrl"),
          without + QStringLiteral(",creature"), QStringLiteral("Card.withAt the beginning of your upkeep,Artifact"),
          QStringLiteral("Creature.withAt the beginning of your end step, draw a card, Land")}) {
        EXPECT_FALSE(rules::ValidSelector::parse(text).isSupported()) << text.toStdString();
    }
}

TEST(T8134Support, PlusEndsTheSentenceKeyword)
{
    const QString text = QStringLiteral("Card.without") + QLatin1String(kMarker) + QStringLiteral("+YouCtrl");
    const rules::ValidSelector one = rules::ValidSelector::parse(text);
    const rules::ValidSelector two = rules::ValidSelector::parse(text + QStringLiteral(",Artifact"));
    EXPECT_EQ(one.unsupported, QStringList{});
    EXPECT_EQ(two.unsupported, QStringList{});
    rules::CardFacts card;
    card.typesKnown = true;
    card.types = {QStringLiteral("Artifact")};
    card.youControl = true;
    card.keywordsKnown = true;
    EXPECT_EQ(one.matches(card), rules::Match::Yes);
    card.youControl = false;
    EXPECT_EQ(one.matches(card), rules::Match::No);
    card.keywords = {QLatin1String(kMarker)};
    card.youControl = true;
    EXPECT_EQ(one.matches(card), rules::Match::No);
    // After the `+` a comma separates alternatives again: this card only matches the second one.
    EXPECT_EQ(two.matches(card), rules::Match::Yes);
}

TEST(T8134Support, OtherSentenceKeywordFormsStayRefused)
{
    for (const char *text : {
             // Only `with` / `without` name a sentence keyword.
             "Card.hasKeywordAt the beginning of your upkeep, destroy this creature",
             "Card.At the beginning of your upkeep, destroy this creature",
             "At the beginning of your upkeep, destroy this creature",
             // No sentence after the opening words.
             "Card.withAt the beginning of ",
             // A `+` inside the sentence ends it.
             "Card.withoutAt the beginning of your upkeep, put a +1/+1 counter on it",
             // Only a sentence with this opening keeps its commas.
             "Card.withoutWhenever this creature attacks, draw a card",
         }) {
        EXPECT_FALSE(rules::ValidSelector::parse(QString::fromLatin1(text)).isSupported()) << text;
    }
}

TEST(T8134Support, AnimateGrantsTheSentenceAsAKeyword)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(kPiper));
    const QMap<QString, QString> svars = script.faces[0].svars;
    // The chain check reads Condition*$ itself; AnimateSpec sees the line without them.
    const QString pay = svars.value(QStringLiteral("Pay"));
    const QString body = pay.left(pay.indexOf(QStringLiteral(" | ConditionDefined$")));
    const rules::AnimateSpec spec = rules::AnimateSpec::parse(rules::ScriptAbility::parse(body), svars);
    EXPECT_EQ(spec.unsupported, QStringList{});
    EXPECT_TRUE(spec.keywords.contains(QLatin1String(kMarker)));
}

TEST(T8134Support, PiperAndTheRealMusicianParseFully)
{
    EXPECT_EQ(cardReasons(QString::fromLatin1(kPiper)), QStringList{});
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile file(folder + "/m/musician.txt");
    if (folder.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    EXPECT_EQ(cardReasons(QString::fromUtf8(file.readAll())), QStringList{});
}

// The slice's other two cards (`valid:Artifact & Land`, `valid:Artifact & Creature.nonArtifact`) use a per-part
// `SacEachValid$`, which t8-472 runs; this only checks their real scripts.
TEST(T8134Support, TheSacrificeEachCardsParseFully)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *path : {"/s/structural_collapse.txt", "/p/perilous_predicament.txt"}) {
        QFile file(folder + QLatin1String(path));
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        EXPECT_EQ(cardReasons(QString::fromUtf8(file.readAll())), QStringList{}) << path;
    }
}

// ---- Server side ----------------------------------------------------------------------------

TEST_F(T8134Test, TargetGainsTheAbilityOnceAndUndoTakesItAway)
{
    startGame();
    Server_Card *first = put(players[0], "Test Piper");
    Server_Card *second = put(players[0], "Test Piper");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(first && second && bear);
    playPiper(first, bear);
    EXPECT_EQ(musicOf(bear), 1);
    EXPECT_EQ(markers(bear), 1);
    // The bear already has the sentence: a second music counter, no second copy of the ability.
    playPiper(second, bear);
    EXPECT_EQ(musicOf(bear), 2);
    EXPECT_EQ(markers(bear), 1);
    undoResolve(players[0]);
    EXPECT_EQ(musicOf(bear), 1);
    EXPECT_EQ(markers(bear), 1) << "the first grant stays";
}

TEST_F(T8134Test, UndoingTheFirstGrantRemovesTheMark)
{
    startGame();
    Server_Card *piper = put(players[0], "Test Piper");
    Server_Card *bear = put(players[0], "Test Bear");
    playPiper(piper, bear);
    ASSERT_EQ(markers(bear), 1);
    undoResolve(players[0]);
    EXPECT_EQ(musicOf(bear), 0);
    EXPECT_EQ(markers(bear), 0);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    EXPECT_EQ(offersFrom(bear).size(), 0);
}

TEST_F(T8134Test, AnOpponentPaysAtTheirOwnUpkeepAfterThePiperLeft)
{
    startGame();
    Server_Card *piper = put(players[0], "Test Piper");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_TRUE(piper && bear);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(piper->getId());
    cmd->set_ability_index(0);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(arrowCmd(players[0], ability, players[1], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk);
    ASSERT_EQ(markers(bear), 1);
    ASSERT_EQ(moveCmd(players[0], {piper}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);

    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[1]).isEmpty()) << "not the piper controller's upkeep";
    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    ASSERT_EQ(phaseCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[1]).size(), 1);
    floatMana(players[1], 'G', 2);
    ASSERT_EQ(resolveCmd(players[1], offers(players[1])[0]), Response::RespOk);
    answer(players[1], 0);
    EXPECT_EQ(pool(players[1], 'G'), 1);
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, bear));
}

TEST_F(T8134Test, UpkeepCostsOnePerMusicCounterAndDecliningDestroys)
{
    startGame();
    Server_Card *first = put(players[0], "Test Piper");
    Server_Card *second = put(players[0], "Test Piper");
    Server_Card *bear = put(players[0], "Test Bear");
    playPiper(first, bear);
    playPiper(second, bear);
    ASSERT_EQ(phaseCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offersFrom(bear).size(), 1);
    floatMana(players[0], 'G', 3);
    ASSERT_EQ(resolveCmd(players[0], offersFrom(bear)[0]), Response::RespOk);
    answer(players[0], 0);
    EXPECT_EQ(pool(players[0], 'G'), 1) << "{1} for each of two music counters";
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, bear));

    toNextUpkeepOfPlayerZero();
    ASSERT_EQ(offersFrom(bear).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offersFrom(bear)[0]), Response::RespOk);
    answer(players[0], 1);
    EXPECT_FALSE(inZone(players[0], ZoneNames::TABLE, bear));
    undoResolve(players[0]);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, QStringLiteral("Test Bear")), 1);
}

} // namespace
