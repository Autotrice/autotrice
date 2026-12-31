/** @file t8_998_enter_under_chosen_opponent_test.cpp
 *  @brief `R:Event$ Moved | Layer$ Control` with a ChoosePlayer / ChangeZone GainControl$ ChosenPlayer body (Abby,
 *         Xantcha, Captive Audience): the caster picks an opponent and the permanent enters under that player's
 * control.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support_card_snapshot.h"
#include "game/effects/library_moves.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat_restrictions.h"
#include "game/server_enter_event.h"
#include "game/server_game.h"
#include "game/server_mutators.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

const char *kLine =
    "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBChooseOpp | "
    "Layer$ Control | Description$ CARDNAME enters under the control of an opponent of your choice.\n"
    "SVar:DBChooseOpp:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | ChoiceTitle$ Choose an "
    "opponent to give control to | AILogic$ Curse | SubAbility$ MoveToPlay\n"
    "SVar:MoveToPlay:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Battlefield | Defined$ "
    "ReplacedCard | GainControl$ ChosenPlayer\n";

const char *kScripts[][2] = {
    {"abby", "Name:Test Abby\nManaCost:1 R G\nTypes:Creature Human\nPT:4/4\n"
             "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ DrawIt | "
             "TriggerDescription$ When CARDNAME enters, draw a card.\n"
             "SVar:DrawIt:DB$ Draw | Defined$ You | NumCards$ 1\n"},
    {"captive", "Name:Test Captive\nManaCost:5 B R\nTypes:Enchantment\n"
                "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ Gain | TriggerZones$ Battlefield | "
                "TriggerDescription$ At the beginning of your upkeep, gain 1 life.\n"
                "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"clone", "Name:Test Clone\nManaCost:3 U\nTypes:Creature Shapeshifter\nPT:0/0\n"
              "K:ETBReplacement:Copy:DBCopy:Optional\n"
              "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other | SpellDescription$ You may have CARDNAME enter as a "
              "copy of any creature on the battlefield.\n"},
    {"revive", "Name:Test Revive\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
               "Battlefield | ValidTgts$ Creature\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"cloner", "Name:Test Cloner\nManaCost:2 U\nTypes:Creature Wizard\nPT:1/1\n"
               "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
               "Execute$ TrigCopy | TriggerDescription$ Copy it.\n"
               "SVar:TrigCopy:DB$ CopyPermanent | ValidTgts$ Permanent.Other\n"},
    {"humantutor", "Name:Test Human Tutor\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | "
                   "Destination$ Battlefield | ChangeType$ Creature.Human | ChangeNum$ 1\n"},
    {"humility", "Name:Test Humility\nManaCost:2 W\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Creature | RemoveAllAbilities$ True\n"},
    {"separator", "Name:Test Separator\nManaCost:3\nTypes:Artifact\n"
                  "A:AB$ ChangeZone | Cost$ 0 | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Creature | "
                  "RememberChanged$ True | SubAbility$ DBCopy\n"
                  "SVar:DBCopy:DB$ CopyPermanent | Defined$ Remembered | SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

const char *kTranscribedCaptive =
    "Name:Test Transcribed Captive\n"
    "ManaCost:5 B R\n"
    "Types:Enchantment\n"
    "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBChooseOpp | Layer$ Control | "
    "Description$ CARDNAME enters under the control of an opponent of your choice.\n"
    "SVar:DBChooseOpp:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | ChoiceTitle$ Choose an opponent to "
    "give control to | AILogic$ Curse | SubAbility$ MoveToPlay\n"
    "SVar:MoveToPlay:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Battlefield | Defined$ ReplacedCard | "
    "GainControl$ ChosenPlayer\n"
    "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ TrigCharm | TriggerZones$ Battlefield | "
    "TriggerDescription$ At the beginning of your upkeep, ABILITY\n"
    "SVar:TrigCharm:DB$ Charm | Choices$ LifePact,DiscardPact,MakeZombies | ChoiceRestriction$ ThisGame\n"
    "SVar:LifePact:DB$ SetLife | Defined$ You | LifeAmount$ 4 | SpellDescription$ Your life total becomes 4.\n"
    "SVar:DiscardPact:DB$ Discard | Defined$ You | Mode$ Hand | SpellDescription$ Discard your hand.\n"
    "SVar:MakeZombies:DB$ Token | TokenAmount$ 5 | TokenScript$ b_2_2_zombie | TokenOwner$ Opponent | "
    "SpellDescription$ Each opponent creates five 2/2 black Zombie creature tokens.\n"
    "SVar:SacMe:6\n"
    "AI:RemoveDeck:Random\n"
    "DeckHas:Ability$Token\n";

// Xantcha's own lines (x/xantcha_sleeper_agent.txt) minus the {3} ability, so CI reads its CantAttack owner line.
const char *kTranscribedXantcha =
    "Name:Test Transcribed Xantcha\n"
    "ManaCost:1 B R\n"
    "Types:Legendary Creature Phyrexian Minion\n"
    "PT:5/5\n"
    "S:Mode$ MustAttack | ValidCreature$ Card.Self | Description$ NICKNAME attacks each combat if able.\n"
    "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBChooseOpp | Layer$ Control | "
    "Description$ CARDNAME enters under the control of an opponent of your choice.\n"
    "SVar:DBChooseOpp:DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | ChoiceTitle$ Choose an opponent to "
    "give control to | AILogic$ Curse | SubAbility$ MoveToPlay\n"
    "SVar:MoveToPlay:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Battlefield | Defined$ ReplacedCard | "
    "GainControl$ ChosenPlayer | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearChosenPlayer$ True\n"
    "S:Mode$ CantAttack | ValidCard$ Card.Self | Target$ Player.CardOwner,Planeswalker.ControlledBy Player.CardOwner | "
    "Description$ NICKNAME can't attack its owner or planeswalkers its owner controls.\n";

/// The Forge script at @p file ("c/captive_audience.txt"), or an empty string when FORGE_CARDSFOLDER is unset.
QString forgeScript(const QString &file)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile f(folder + QStringLiteral("/") + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly | QIODevice::Text) ? QString::fromUtf8(f.readAll())
                                                                              : QString();
}

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Abby", "main");
    deck.addCard("Test Captive", "main");
    deck.addCard("Test Transcribed Captive", "main");
    deck.addCard("Captive Audience", "main");
    deck.addCard("Xantcha, Sleeper Agent", "main");
    deck.addCard("Test Transcribed Xantcha", "main");
    deck.addCard("Test Clone", "main");
    deck.addCard("Test Revive", "main");
    deck.addCard("Test Human Tutor", "main");
    deck.addCard("Test Cloner", "main");
    deck.addCard("Test Separator", "main");
    deck.addCard("Test Humility", "main");
    deck.addCard("Test Doom", "main");
    deck.addCard("Test Warp", "main");
    deck.addCard("Test Conjure Abby", "main");
    deck.addCard("Test Conjure Bear", "main");
    deck.addCard("Test Draw Then Conjure Abby", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EnterUnderChosenTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    int count = 3;

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("abby", QString::fromLatin1(kScripts[0][1]) + QString::fromLatin1(kLine));
        server.library.addScript("captive", QString::fromLatin1(kScripts[1][1]) + QString::fromLatin1(kLine));
        // The cards' own Forge files, for the tests that read them; those tests skip when FORGE_CARDSFOLDER is unset.
        server.library.addScript("transcribedcaptive", QString::fromLatin1(kTranscribedCaptive));
        server.library.addScript("transcribedxantcha", QString::fromLatin1(kTranscribedXantcha));
        for (const auto &[file, key] : {std::pair{"c/captive_audience.txt", "realcaptive"},
                                        std::pair{"x/xantcha_sleeper_agent.txt", "realxantcha"}}) {
            const QString script = forgeScript(QString::fromLatin1(file));
            if (!script.isEmpty()) {
                server.library.addScript(key, script);
            }
        }
        server.library.addScript("clone", kScripts[2][1]);
        server.library.addScript("revive", kScripts[3][1]);
        server.library.addScript("bear", kScripts[4][1]);
        server.library.addScript("humantutor", kScripts[6][1]);
        server.library.addScript("cloner", kScripts[5][1]);
        server.library.addScript("separator", kScripts[8][1]);
        server.library.addScript("humility", kScripts[7][1]);
        server.library.addScript("doom", "Name:Test Doom\nManaCost:B\nTypes:Instant\n"
                                         "A:SP$ Destroy | ValidTgts$ Creature\n");
        server.library.addScript("warp", "Name:Test Warp\nManaCost:B\nTypes:Instant\n"
                                         "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | "
                                         "Destination$ Library\n");
        server.library.addScript("conjureabby",
                                 "Name:Test Conjure Abby\nManaCost:G\nTypes:Sorcery\n"
                                 "A:SP$ MakeCard | Conjure$ True | Name$ Test Abby | Zone$ Battlefield\n");
        server.library.addScript("conjurebear",
                                 "Name:Test Conjure Bear\nManaCost:G\nTypes:Sorcery\n"
                                 "A:SP$ MakeCard | Conjure$ True | Name$ Test Bear | Zone$ Battlefield\n");
        server.library.addScript("drawconjureabby",
                                 "Name:Test Draw Then Conjure Abby\nManaCost:G\nTypes:Sorcery\n"
                                 "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBMake\n"
                                 "SVar:DBMake:DB$ MakeCard | Conjure$ True | Name$ Test Abby | Zone$ Battlefield\n");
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
                          .maxPlayers = count,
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
        ResponseContainer rc(0);
        for (int i = 0; i < count; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < count; ++i) {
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
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) {
                    if (card->getName() == name) {
                        return card;
                    }
                }
                return nullptr;
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto code = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    void answer(int option)
    {
        GameCommand command;
        auto *reply = command.MutableExtension(Command_PromptResponse::ext);
        reply->set_prompt_id(pendingId());
        reply->add_option(option);
        GameEventStorage done;
        ResponseContainer rc(0);
        EXPECT_EQ(players[0]->processGameCommand(command, rc, done), Response::RespOk);
        done.sendToGame(game);
    }

    static Server_Card *onTable(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }
};

} // namespace

TEST_F(EnterUnderChosenTest, ParserReadsTheExactLineAndNothingLooser)
{
    const auto spec = [](const QString &line, const QString &chooser) {
        rules::CardFace face;
        face.svars.insert(QStringLiteral("DBChooseOpp"), chooser);
        face.svars.insert(QStringLiteral("MoveToPlay"),
                          QStringLiteral("DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Battlefield | "
                                         "Defined$ ReplacedCard | GainControl$ ChosenPlayer"));
        return rules::ReplacementSpec::parse(face, rules::ScriptAbility::parse(line));
    };
    const QString line = QStringLiteral("Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ "
                                        "DBChooseOpp | Layer$ Control");
    const QString good = QStringLiteral(
        "DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | AILogic$ Curse | SubAbility$ MoveToPlay");
    EXPECT_EQ(spec(line, good).kind, rules::ReplacementSpec::EnterUnderChosenControl);
    EXPECT_TRUE(spec(line, good).isApplied());
    EXPECT_FALSE(
        spec(line, QString(good).replace(QStringLiteral("Player.Opponent"), QStringLiteral("Player"))).isApplied());
    EXPECT_FALSE(
        spec(QString(line).replace(QStringLiteral("Card.Self"), QStringLiteral("Creature")), good).isApplied());
}

TEST_F(EnterUnderChosenTest, TwoOpponentsAskAndTheChosenOneControlsIt)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Abby", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(pendingId(), 0u) << "two opponents: the caster is asked";
    answer(1); // the second opponent
    Server_Card *abby = onTable(players[2], "Test Abby");
    ASSERT_NE(abby, nullptr);
    EXPECT_EQ(onTable(players[0], "Test Abby"), nullptr);
    EXPECT_EQ(abby->getOwnerPlayerId(), players[0]->getPlayerId());
    EXPECT_EQ(abby->getZone()->getPlayer(), players[2]);

    // The chosen player controls the enters trigger.
    bool offered = false;
    for (Server_Card *card : players[2]->getZones().value(ZoneNames::STACK)->getCards()) {
        offered = offered || card->isOfferedTrigger();
    }
    EXPECT_TRUE(offered);
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(card->isOfferedTrigger());
    }
}

TEST_F(EnterUnderChosenTest, OneOpponentIsNotAsked)
{
    count = 2;
    startGame();
    Server_Card *spell = put(players[0], "Test Abby", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u);
    EXPECT_NE(onTable(players[1], "Test Abby"), nullptr);
}

TEST_F(EnterUnderChosenTest, UndoPutsTheSpellBackOnTheCastersStack)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Abby", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    answer(0);
    ASSERT_NE(onTable(players[1], "Test Abby"), nullptr);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(onTable(players[1], "Test Abby"), nullptr);
    EXPECT_EQ(onTable(players[0], "Test Abby"), nullptr);
    bool onStack = false;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        onStack = onStack || card->getName() == QLatin1String("Test Abby");
    }
    EXPECT_TRUE(onStack);
}

TEST_F(EnterUnderChosenTest, AHandMoveCannotHonourItAndIsRefused)
{
    startGame();
    Server_Card *inHand = put(players[0], "Test Abby", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->set_target_player_id(players[0]->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    cmd->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
    GameEventStorage ges;
    ResponseContainer rc(0);
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_GT(uis[0]->notices.count(Event_GameLogNotice::RESOLVE_REFUSED), 0);
    for (Server_Player *p : players) {
        EXPECT_EQ(onTable(p, "Test Abby"), nullptr) << "the refused move must not put the card on any battlefield";
    }
    EXPECT_EQ(inHand->getZone()->getName(), QString(ZoneNames::HAND));
}

TEST_F(EnterUnderChosenTest, ARouteThatCannotHonourItIsRefusedBeforeTheMove)
{
    startGame();
    Server_Card *inHand = put(players[0], "Test Abby", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    PreMoveEnterItem item;
    item.card = inHand;
    item.controller = players[0];
    item.displayName = inHand->getName();
    QList<EnterPlan> plans;
    QString error;
    bool asked = false;
    const EnterBatch::AskFn ask = [&asked](const PromptSpec &, QStringList &) {
        asked = true;
        return false;
    };
    EXPECT_FALSE(EnterBatch::planPreMove(game, server.library, {item}, ask, plans, {}, &error));
    EXPECT_FALSE(error.isEmpty());
    EXPECT_FALSE(asked);
    EXPECT_EQ(onTable(players[0], "Test Abby"), nullptr);
}

TEST_F(EnterUnderChosenTest, TheChosenPlayerControlsTheUpkeepTrigger)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Captive", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    answer(1); // the second opponent
    ASSERT_NE(onTable(players[2], "Test Captive"), nullptr);
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(1);
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(card->isOfferedTrigger()) << "the owner's upkeep does not trigger it";
    }
    game->setActivePlayer(players[2]->getPlayerId());
    game->setActivePhase(1);
    bool offered = false;
    for (Server_Card *card : players[2]->getZones().value(ZoneNames::STACK)->getCards()) {
        offered = offered || card->isOfferedTrigger();
    }
    EXPECT_TRUE(offered) << "the chosen player's upkeep triggers it";
}

TEST_F(EnterUnderChosenTest, TheTranscribedCaptiveAudienceUpkeepTriggerBelongsToTheChosenPlayer)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Transcribed Captive", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    answer(1);
    ASSERT_NE(onTable(players[2], "Test Transcribed Captive"), nullptr);
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(1);
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(card->isOfferedTrigger()) << "the owner's upkeep does not trigger it";
    }
    game->setActivePlayer(players[2]->getPlayerId());
    game->setActivePhase(1);
    int offered = 0;
    for (Server_Card *card : players[2]->getZones().value(ZoneNames::STACK)->getCards()) {
        offered += card->isOfferedTrigger() ? 1 : 0;
    }
    EXPECT_EQ(offered, 1) << "the chosen player's upkeep triggers the Charm, once";
    for (Server_Card *card : players[1]->getZones().value(ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(card->isOfferedTrigger()) << "the other opponent's stack has none";
    }
    EXPECT_EQ(onTable(players[2], "Test Transcribed Captive")->getOwnerPlayerId(), players[0]->getPlayerId());
}

TEST_F(EnterUnderChosenTest, TheRealCaptiveAudienceUpkeepTriggerBelongsToTheChosenPlayer)
{
    if (forgeScript(QStringLiteral("c/captive_audience.txt")).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set: the real Captive Audience file was not read";
    }
    startGame();
    Server_Card *spell = put(players[0], "Captive Audience", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    answer(1);
    ASSERT_NE(onTable(players[2], "Captive Audience"), nullptr);
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(1);
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(card->isOfferedTrigger()) << "the owner's upkeep does not trigger it";
    }
    game->setActivePlayer(players[2]->getPlayerId());
    game->setActivePhase(1);
    int offered = 0;
    for (Server_Card *card : players[2]->getZones().value(ZoneNames::STACK)->getCards()) {
        offered += card->isOfferedTrigger() ? 1 : 0;
    }
    EXPECT_EQ(offered, 1) << "the chosen player's upkeep triggers the real Charm, once";
    for (Server_Card *card : players[1]->getZones().value(ZoneNames::STACK)->getCards()) {
        EXPECT_FALSE(card->isOfferedTrigger()) << "the other opponent's stack has none";
    }
    EXPECT_EQ(onTable(players[2], "Captive Audience")->getOwnerPlayerId(), players[0]->getPlayerId());
}

TEST_F(EnterUnderChosenTest, TheRealXantchaEntersUnderTheChosenOpponentAndStaysOwnedByTheCaster)
{
    if (forgeScript(QStringLiteral("x/xantcha_sleeper_agent.txt")).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set: the real Xantcha file was not read";
    }
    startGame();
    Server_Card *spell = put(players[0], "Xantcha, Sleeper Agent", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    answer(1);
    Server_Card *xantcha = onTable(players[2], "Xantcha, Sleeper Agent");
    ASSERT_NE(xantcha, nullptr);
    EXPECT_EQ(onTable(players[0], "Xantcha, Sleeper Agent"), nullptr);
    EXPECT_EQ(xantcha->getOwnerPlayerId(), players[0]->getPlayerId());
    // Entered under player 2, owned by player 0: it can't attack its owner but can attack the other opponent.
    auto attackOn = [&](int defender) {
        CombatAttack a;
        a.attackerPlayerId = players[2]->getPlayerId();
        a.attackerCardId = xantcha->getId();
        a.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {a}, false);
    };
    EXPECT_EQ(attackOn(players[0]->getPlayerId()).size(), 1) << "can't attack its owner";
    EXPECT_TRUE(attackOn(players[1]->getPlayerId()).isEmpty()) << "can still attack another player";
}

// The same check as the real-file test below, on the transcribed lines, so it runs without FORGE_CARDSFOLDER.
TEST_F(EnterUnderChosenTest, TheTranscribedXantchaCannotAttackItsOwner)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Transcribed Xantcha", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    answer(1);
    Server_Card *xantcha = onTable(players[2], "Test Transcribed Xantcha");
    ASSERT_NE(xantcha, nullptr);
    EXPECT_EQ(xantcha->getOwnerPlayerId(), players[0]->getPlayerId());
    auto attackOn = [&](int defender) {
        CombatAttack a;
        a.attackerPlayerId = players[2]->getPlayerId();
        a.attackerCardId = xantcha->getId();
        a.defenderPlayerId = defender;
        return combatRestrictionIssues(game, server.library, {a}, false);
    };
    EXPECT_EQ(attackOn(players[0]->getPlayerId()).size(), 1) << "can't attack its owner";
    EXPECT_TRUE(attackOn(players[1]->getPlayerId()).isEmpty()) << "can still attack another player";
}

TEST_F(EnterUnderChosenTest, AMoveThatSkipsEveryCallerCheckIsRefusedInTheSharedMove)
{
    // mutators::moveCard is what every route ends in, so the refusal holds with no guard in the caller.
    startGame();
    Server_Card *dead = put(players[0], "Test Abby", ZoneNames::GRAVE);
    ASSERT_NE(dead, nullptr);
    CardToMove move;
    move.set_card_id(dead->getId());
    GameEventStorage ges;
    EXPECT_EQ(mutators::moveCard(players[0], ges, players[0]->getZones().value(ZoneNames::GRAVE), {&move},
                                 players[0]->getZones().value(ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    ges.sendToGame(game);
    EXPECT_GT(uis[0]->notices.count(Event_GameLogNotice::RESOLVE_REFUSED), 0);
    for (Server_Player *p : players) {
        EXPECT_EQ(onTable(p, "Test Abby"), nullptr);
    }
    EXPECT_EQ(dead->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(EnterUnderChosenTest, AnEffectMoveFromTheGraveyardIsRefusedBeforeTheCardMoves)
{
    startGame();
    Server_Card *dead = put(players[0], "Test Abby", ZoneNames::GRAVE);
    ASSERT_NE(dead, nullptr);
    GameEventStorage ges;
    effectsupport::moveCards(ges, players[0], players[0]->getZones().value(ZoneNames::GRAVE), {dead},
                             players[0]->getZones().value(ZoneNames::TABLE), 0);
    ges.sendToGame(game);
    EXPECT_GT(uis[0]->notices.count(Event_GameLogNotice::RESOLVE_REFUSED), 0);
    for (Server_Player *p : players) {
        EXPECT_EQ(onTable(p, "Test Abby"), nullptr);
    }
    EXPECT_EQ(dead->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(EnterUnderChosenTest, ALineWithAnOwnerDefinedChangeZoneIsNotRead)
{
    rules::CardFace face;
    face.svars.insert(
        QStringLiteral("DBChooseOpp"),
        QStringLiteral("DB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ MoveToPlay"));
    face.svars.insert(QStringLiteral("MoveToPlay"),
                      QStringLiteral("DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Battlefield | "
                                     "Defined$ ReplacedCard | GainControl$ ChosenPlayer"));
    const auto line = rules::ScriptAbility::parse(QStringLiteral(
        "Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBChooseOpp | Layer$ Control"));
    EXPECT_TRUE(rules::ReplacementSpec::parse(face, line).isApplied());
    face.svars.insert(QStringLiteral("DBChangeZone2"),
                      QStringLiteral("DB$ ChangeZone | DefinedPlayer$ CardOwner | Origin$ Hand | Destination$ "
                                     "Battlefield | ChangeType$ Land | ChangeNum$ 1"));
    EXPECT_FALSE(rules::ReplacementSpec::parse(face, line).isApplied());
}

TEST_F(EnterUnderChosenTest, ACloneNeverEntersAsACopyOfAPermanentThatEntersUnderAChosenControl)
{
    startGame();
    Server_Card *abby = put(players[0], "Test Abby", ZoneNames::STACK);
    ASSERT_NE(abby, nullptr);
    ASSERT_EQ(resolve(players[0], abby), Response::RespOk);
    answer(1);
    ASSERT_NE(onTable(players[2], "Test Abby"), nullptr);
    Server_Card *clone = put(players[0], "Test Clone", ZoneNames::STACK);
    ASSERT_NE(clone, nullptr);
    uis[0]->notices.clear();
    ASSERT_EQ(resolve(players[0], clone), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u) << "the copy of Abby is not on offer: "
                               << (game->getPendingResolve() && !game->getPendingResolve()->spec.options.isEmpty()
                                       ? game->getPendingResolve()->spec.options.first().label.toStdString()
                                       : "");
    EXPECT_GT(uis[0]->notices.count(Event_GameLogNotice::RESOLVE_REFUSED), 0);
    EXPECT_EQ(onTable(players[0], "Test Abby"), nullptr) << "no copy of Abby under the caster";
}

TEST_F(EnterUnderChosenTest, WithNoOpponentLeftTheRouteIsRefusedBeforeTheMove)
{
    count = 2;
    startGame();
    Server_Card *inHand = put(players[0], "Test Abby", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    players[1]->setConceded(true);
    PreMoveEnterItem item;
    item.card = inHand;
    item.controller = players[0];
    item.displayName = inHand->getName();
    item.honoursEnterControl = true;
    QList<EnterPlan> plans;
    QString error;
    const EnterBatch::AskFn ask = [](const PromptSpec &, QStringList &) { return false; };
    EXPECT_FALSE(EnterBatch::planPreMove(game, server.library, {item}, ask, plans, {}, &error));
    EXPECT_FALSE(error.isEmpty());
    EXPECT_EQ(onTable(players[0], "Test Abby"), nullptr);
}

TEST_F(EnterUnderChosenTest, AReanimationSpellLeavesTheCardInTheGraveyard)
{
    startGame();
    Server_Card *dead = put(players[0], "Test Abby", ZoneNames::GRAVE);
    ASSERT_NE(dead, nullptr);
    Server_Card *spell = put(players[0], "Test Revive", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::GRAVE);
    arrow.set_target_card_id(dead->getId());
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
    uis[0]->notices.clear();
    resolve(players[0], spell);
    EXPECT_GT(uis[0]->notices.count(Event_GameLogNotice::RESOLVE_REFUSED), 0) << "the refusal ran";
    for (Server_Player *p : players) {
        EXPECT_EQ(onTable(p, "Test Abby"), nullptr) << "never entered under the wrong player";
    }
    EXPECT_EQ(dead->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(EnterUnderChosenTest, AManualTokenOfACardThatEntersUnderAChosenOpponentIsRefused)
{
    startGame();
    uis[0]->notices.clear();
    Command_CreateToken cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_name("Test Abby");
    cmd.set_x(0);
    cmd.set_y(0);
    cmd.set_count(1);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdCreateToken(cmd, rc, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_GT(uis[0]->notices.count(Event_GameLogNotice::RESOLVE_REFUSED), 0);
    for (Server_Player *p : players) {
        EXPECT_EQ(onTable(p, "Test Abby"), nullptr);
    }
    Command_CreateToken plain;
    plain.set_zone(ZoneNames::TABLE);
    plain.set_card_name("Test Bear");
    plain.set_x(0);
    plain.set_y(0);
    plain.set_count(1);
    GameEventStorage plainGes;
    ASSERT_EQ(players[0]->cmdCreateToken(plain, rc, plainGes), Response::RespOk);
    EXPECT_NE(onTable(players[0], "Test Bear"), nullptr) << "a token without the line is unaffected";
}

TEST_F(EnterUnderChosenTest, AConjuredCardThatEntersUnderAChosenOpponentIsRefusedBeforeItExists)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Draw Then Conjure Abby", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    const int handBefore = int(hand->getCards().size());
    uis[0]->notices.clear();
    ASSERT_EQ(resolve(players[0], spell), Response::RespContextError);
    EXPECT_GT(uis[0]->notices.count(Event_GameLogNotice::RESOLVE_REFUSED), 0);
    EXPECT_EQ(int(hand->getCards().size()), handBefore) << "the earlier Draw link did not happen either";
    for (Server_Player *p : players) {
        EXPECT_EQ(onTable(p, "Test Abby"), nullptr);
    }
}

TEST_F(EnterUnderChosenTest, AConjuredCardWithoutTheLineEntersAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Conjure Bear", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(onTable(players[0], "Test Bear"), nullptr);
    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(onTable(players[0], "Test Bear"), nullptr);
}

TEST_F(EnterUnderChosenTest, ASearchedCardIsRefusedBeforeItEntersUnderTheSearcher)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Human Tutor", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(pendingId(), 0u) << "the searcher is asked which card to take";
    const auto options = game->getPendingResolve()->spec.options;
    int abbyOption = -1;
    for (int i = 0; i < options.size(); ++i) {
        if (options[i].label == QLatin1String("Test Abby")) {
            abbyOption = i;
        }
    }
    ASSERT_GE(abbyOption, 0) << "Test Abby is on offer";
    answer(abbyOption);
    EXPECT_GT(uis[0]->notices.count(Event_GameLogNotice::RESOLVE_REFUSED), 0);
    bool stillInLibrary = false;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::DECK)->getCards()) {
        stillInLibrary = stillInLibrary || card->getName() == QLatin1String("Test Abby");
    }
    EXPECT_TRUE(stillInLibrary) << "the refused card stays in the library";
    for (Server_Player *p : players) {
        EXPECT_EQ(onTable(p, "Test Abby"), nullptr) << "a tutored card must not enter under the wrong player";
    }
}

namespace
{
int namedOnAnyTable(Server_Player *const *players, int count, const char *name)
{
    int n = 0;
    for (int i = 0; i < count; ++i) {
        for (const Server_Card *card : players[i]->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getName() == QLatin1String(name) ? 1 : 0;
        }
    }
    return n;
}
} // namespace

namespace
{
/// Casts Test Cloner (its enters trigger copies a permanent) and aims the offered trigger at @p target, then resolves
/// it.
void copyTriggerAt(Server_Game *game, Server_Player *caster, Server_Card *target, Server_Player *targetOwner)
{
    // Not put(): the copy trigger is offered from the move's events.
    Server_CardZone *deck = caster->getZones().value(ZoneNames::DECK);
    const QList<Server_Card *> cards = deck->getCards();
    int index = -1;
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getName() == QLatin1String("Test Cloner")) {
            index = i;
        }
    }
    ASSERT_GE(index, 0);
    CardToMove move;
    move.set_card_id(index);
    GameEventStorage moveGes;
    ASSERT_EQ(caster->moveCard(moveGes, deck, {&move}, caster->getZones().value(ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    game->offerTriggers(moveGes);
    const auto stack = caster->getZones().value(ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    Server_Card *trigger = stack.last();
    Command_CreateArrow arrow;
    arrow.set_start_player_id(caster->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(trigger->getId());
    arrow.set_target_player_id(targetOwner->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(target->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(trigger->getId());
    ResponseContainer rrc(0);
    GameEventStorage ges;
    (void)caster->processGameCommand(command, rrc, ges);
    ges.sendToGame(game);
}
} // namespace

TEST_F(EnterUnderChosenTest, ACopyTokenOfAChosenControlPermanentIsRefusedBeforeAnyTokenExists)
{
    startGame();
    Server_Card *abby = put(players[0], "Test Abby", ZoneNames::STACK);
    ASSERT_NE(abby, nullptr);
    ASSERT_EQ(resolve(players[0], abby), Response::RespOk);
    answer(1);
    Server_Card *original = onTable(players[2], "Test Abby");
    ASSERT_NE(original, nullptr);
    ASSERT_EQ(namedOnAnyTable(players, 3, "Test Abby"), 1);

    uis[0]->notices.clear();
    copyTriggerAt(game, players[0], original, players[2]);
    EXPECT_GT(uis[0]->notices.count(Event_GameLogNotice::RESOLVE_REFUSED), 0);
    EXPECT_EQ(namedOnAnyTable(players, 3, "Test Abby"), 1) << "no copy of Abby exists under any player";
    EXPECT_EQ(onTable(players[0], "Test Abby"), nullptr);
    EXPECT_EQ(pendingId(), 0u);

    // Undo after the refusal changes nothing it did not change: the original is where it was.
    Command_UndoResolve undo;
    ResponseContainer urc(0);
    GameEventStorage undoGes;
    (void)players[0]->cmdUndoResolve(undo, urc, undoGes);
    EXPECT_EQ(namedOnAnyTable(players, 3, "Test Abby"), 1);
    EXPECT_EQ(onTable(players[2], "Test Abby"), original);
}

TEST_F(EnterUnderChosenTest, ACopyTokenOfAPermanentThatIsItselfACopyOfAChosenControlCardIsRefused)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bear->setCopyOf("Test Abby"); // its copiable values are Abby's, so copyBlock's token-or-copy skip applies
    const int before = int(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size());
    uis[0]->notices.clear();
    copyTriggerAt(game, players[0], bear, players[0]);
    EXPECT_GT(uis[0]->notices.count(Event_GameLogNotice::RESOLVE_REFUSED), 0);
    // Only the cloner itself joined the battlefield: no token copy of the copy exists.
    EXPECT_EQ(int(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size()), before + 1);
    EXPECT_EQ(pendingId(), 0u);
}

TEST_F(EnterUnderChosenTest, ACopyTokenOfATokenScriptSourceWithTheChosenControlLineIsRefused)
{
    server.library.addTokenScript("abbytoken", QString::fromLatin1("Name:Abby Token\nManaCost:no cost\nTypes:Creature "
                                                                   "Human\nPT:4/4\n") +
                                                   QString::fromLatin1(kLine));
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bear->setTokenScript("abbytoken");
    const int before = int(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size());
    uis[0]->notices.clear();
    copyTriggerAt(game, players[0], bear, players[0]);
    EXPECT_GT(uis[0]->notices.count(Event_GameLogNotice::RESOLVE_REFUSED), 0);
    EXPECT_EQ(int(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size()), before + 1);
}

TEST_F(EnterUnderChosenTest, ANullMoverIsRefusedNotLetThrough)
{
    startGame();
    Server_Card *inHand = put(players[0], "Test Abby", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    GameEventStorage ges;
    EXPECT_TRUE(EnterBatch::refuseUnhonourableHandEntry(game, nullptr, inHand, ges));
    EXPECT_EQ(inHand->getZone()->getName(), QString(ZoneNames::HAND)) << "the card stays where it was";
    for (Server_Player *p : players) {
        EXPECT_EQ(onTable(p, "Test Abby"), nullptr);
    }
}

TEST_F(EnterUnderChosenTest, TheExemptionIsForTheOneCardNotForEveryMoveTheMoverMakes)
{
    startGame();
    Server_Card *abby = put(players[0], "Test Abby", ZoneNames::HAND);
    Server_Card *captive = put(players[0], "Test Captive", ZoneNames::HAND);
    ASSERT_NE(abby, nullptr);
    ASSERT_NE(captive, nullptr);
    CardToMove moveAbby;
    moveAbby.set_card_id(abby->getId());
    CardToMove moveCaptive;
    moveCaptive.set_card_id(captive->getId());
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    {
        const Server_AbstractPlayer::EnterControlHonoured honoured(players[0], abby);
        GameEventStorage ges;
        EXPECT_EQ(mutators::moveCard(players[0], ges, hand, {&moveCaptive}, table, 0, 0), Response::RespOk);
        ges.sendToGame(game);
        EXPECT_EQ(captive->getZone()->getName(), QString(ZoneNames::HAND))
            << "another card moved in the same window is still checked";
        GameEventStorage ges2;
        EXPECT_EQ(mutators::moveCard(players[0], ges2, hand, {&moveAbby}, table, 0, 0), Response::RespOk);
        ges2.sendToGame(game);
        EXPECT_NE(onTable(players[0], "Test Abby"), nullptr) << "the honoured card passes";
    }
}

TEST_F(EnterUnderChosenTest, WithAutomationOffEveryRouteLeavesTheMoveToThePlayers)
{
    startGame(false);
    Server_Card *abby = put(players[0], "Test Abby", ZoneNames::HAND);
    ASSERT_NE(abby, nullptr);
    GameEventStorage ges;
    EXPECT_FALSE(EnterBatch::refuseUnhonourableHandEntry(game, players[0], abby, ges));
    CardToMove move;
    move.set_card_id(abby->getId());
    EXPECT_EQ(mutators::moveCard(players[0], ges, players[0]->getZones().value(ZoneNames::HAND), {&move},
                                 players[0]->getZones().value(ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    ges.sendToGame(game);
    EXPECT_NE(onTable(players[0], "Test Abby"), nullptr) << "manual mode: the move is the player's";
}

static Response::ResponseCode moveFromHand(Server_Game *game, Server_Player *player, const QList<Server_Card *> &cards)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(player->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    cmd->set_target_player_id(player->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    for (const Server_Card *card : cards) {
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
    }
    GameEventStorage ges;
    ResponseContainer rc(0);
    const auto code = player->processGameCommand(command, rc, ges);
    ges.sendToGame(game);
    return code;
}

TEST_F(EnterUnderChosenTest, OneRefusedCardInAMultiCardMoveLeavesTheOthersMoving)
{
    startGame();
    Server_Card *abby = put(players[0], "Test Abby", ZoneNames::HAND);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(abby, nullptr);
    ASSERT_NE(bear, nullptr);
    CardToMove moveAbby;
    moveAbby.set_card_id(abby->getId());
    CardToMove moveBear;
    moveBear.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(mutators::moveCard(players[0], ges, players[0]->getZones().value(ZoneNames::HAND), {&moveAbby, &moveBear},
                                 players[0]->getZones().value(ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    ges.sendToGame(game);
    EXPECT_GT(uis[0]->notices.count(Event_GameLogNotice::RESOLVE_REFUSED), 0);
    EXPECT_EQ(abby->getZone()->getName(), QString(ZoneNames::HAND)) << "the refused card stays in hand";
    for (Server_Player *p : players) {
        EXPECT_EQ(onTable(p, "Test Abby"), nullptr);
    }
    EXPECT_NE(onTable(players[0], "Test Bear"), nullptr)
        << "the legal card still moves; it is in " << bear->getZone()->getName().toStdString();
}

TEST_F(EnterUnderChosenTest, EveryCardRefusedReturnsOkAndMovesNothing)
{
    startGame();
    Server_Card *abby = put(players[0], "Test Abby", ZoneNames::HAND);
    Server_Card *captive = put(players[0], "Test Captive", ZoneNames::HAND);
    ASSERT_NE(abby, nullptr);
    ASSERT_NE(captive, nullptr);
    // Pinned: a fully refused move answers RespOk (the refusal notices are the report), not an error code.
    EXPECT_EQ(moveFromHand(game, players[0], {abby, captive}), Response::RespOk);
    EXPECT_GE(uis[0]->notices.count(Event_GameLogNotice::RESOLVE_REFUSED), 1);
    EXPECT_EQ(abby->getZone()->getName(), QString(ZoneNames::HAND));
    EXPECT_EQ(captive->getZone()->getName(), QString(ZoneNames::HAND));
}

TEST_F(EnterUnderChosenTest, ACopyOfAChosenControlCardInAPublicZoneIsRefusedBeforeAnyTokenExists)
{
    startGame();
    Server_Card *separator = put(players[0], "Test Separator", ZoneNames::TABLE);
    Server_Card *dead = put(players[0], "Test Abby", ZoneNames::GRAVE);
    ASSERT_NE(separator, nullptr);
    ASSERT_NE(dead, nullptr);

    Command_ActivateAbility activate;
    activate.set_card_id(separator->getId());
    activate.set_ability_index(0);
    activate.set_pay_cost(false);
    ResponseContainer arc(0);
    GameEventStorage agesx;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, arc, agesx), Response::RespOk);
    const auto stack = players[0]->getZones().value(ZoneNames::STACK)->getCards();
    ASSERT_FALSE(stack.isEmpty());
    Server_Card *ability = stack.last();
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(ability->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::GRAVE);
    arrow.set_target_card_id(dead->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);

    uis[0]->notices.clear();
    (void)resolve(players[0], ability);
    EXPECT_GT(uis[0]->notices.count(Event_GameLogNotice::RESOLVE_REFUSED), 0);
    EXPECT_EQ(namedOnAnyTable(players, 3, "Test Abby"), 0) << "no token copy of Abby exists under any player";
    EXPECT_EQ(pendingId(), 0u);
}

TEST_F(EnterUnderChosenTest, ARefusedSpellEnterRecordsNoUndoStepAndReportsFailure)
{
    startGame();
    Server_Card *abby = put(players[0], "Test Abby", ZoneNames::STACK);
    ASSERT_NE(abby, nullptr);
    QList<ResolveUndoStep> steps;
    GameEventStorage ges;
    // The shared move refuses a chosen-control card that no resolve planned: it stays on the stack.
    EXPECT_FALSE(effecthandlers::enterPermanentSpell(game, players[0], abby, ges, steps));
    EXPECT_TRUE(steps.isEmpty());
    EXPECT_EQ(abby->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(namedOnAnyTable(players, 3, "Test Abby"), 0);
}

TEST_F(EnterUnderChosenTest, ARefusedLibraryMoveOntoTheBattlefieldReportsFailureAndLeavesTheCard)
{
    startGame();
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    int abbyId = -1;
    for (const Server_Card *card : deck->getCards()) {
        if (card->getName() == QLatin1String("Test Abby")) {
            abbyId = card->getId();
        }
    }
    ASSERT_GE(abbyId, 0);
    const qsizetype before = deck->getCards().size();
    GameEventStorage ges;
    int landed = 0;
    EXPECT_FALSE(librarymoves::moveLibraryCard(
        players[0], players[0], ges, abbyId, players[0]->getZones().value(ZoneNames::TABLE), 0, false, false, &landed));
    EXPECT_EQ(landed, -1);
    EXPECT_EQ(deck->getCards().size(), before);
    EXPECT_EQ(namedOnAnyTable(players, 3, "Test Abby"), 0);
}

// Humility-type ability loss: the planner decides the line is lost, so the card enters under its caster (CR 614.12:
// the card is judged as it would exist on the battlefield, which Forge's lookahead LKI copy also does). The move must
// agree with that plan instead of being refused by the shared hand-entry check.
TEST_F(EnterUnderChosenTest, WhenTheLineIsLostToAbilityLossTheCardEntersUnderItsCasterAndUndoRestoresIt)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Humility", ZoneNames::TABLE), nullptr);
    Server_Card *spell = put(players[0], "Test Abby", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u) << "nothing is asked: the line is lost";
    Server_Card *abby = onTable(players[0], "Test Abby");
    ASSERT_NE(abby, nullptr) << "the spell must resolve onto its caster's battlefield";
    EXPECT_EQ(abby->getOwnerPlayerId(), players[0]->getPlayerId());
    EXPECT_EQ(onTable(players[1], "Test Abby"), nullptr);
    EXPECT_EQ(onTable(players[2], "Test Abby"), nullptr);

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_EQ(onTable(players[0], "Test Abby"), nullptr);
    bool onStack = false;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::STACK)->getCards()) {
        onStack = onStack || card->getName() == QLatin1String("Test Abby");
    }
    EXPECT_TRUE(onStack);
}

TEST_F(EnterUnderChosenTest, UndoAfterDestroyRestoresTheCardToTheBattlefield)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Abby", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    answer(1); // the second opponent
    Server_Card *abby = onTable(players[2], "Test Abby");
    ASSERT_NE(abby, nullptr);

    Server_Card *doom = put(players[0], "Test Doom", ZoneNames::STACK);
    ASSERT_NE(doom, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(doom->getId());
    arrow.set_target_player_id(players[2]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(abby->getId());
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
    ASSERT_EQ(resolve(players[0], doom), Response::RespOk);
    EXPECT_EQ(onTable(players[2], "Test Abby"), nullptr) << "Abby is destroyed";

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_NE(onTable(players[2], "Test Abby"), nullptr) << "Abby is back on the battlefield";
}

TEST_F(EnterUnderChosenTest, UndoAfterBounceRestoresTheCardToTheBattlefield)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Abby", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    answer(1); // the second opponent
    Server_Card *abby = onTable(players[2], "Test Abby");
    ASSERT_NE(abby, nullptr);

    Server_Card *warp = put(players[0], "Test Warp", ZoneNames::STACK);
    ASSERT_NE(warp, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(warp->getId());
    arrow.set_target_player_id(players[2]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(abby->getId());
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }
    ASSERT_EQ(resolve(players[0], warp), Response::RespOk);
    EXPECT_EQ(onTable(players[2], "Test Abby"), nullptr) << "Abby is bounced to the library";

    Command_UndoResolve undo;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, ges), Response::RespOk);
    EXPECT_NE(onTable(players[2], "Test Abby"), nullptr) << "Abby is back on the battlefield";
}
