/** @file t8_701_set_constraint_part_1_test.cpp
 *  @brief Multi-picks constrained as a set: different powers or mana values, a total power or card type limit, a shared
 *         land type, one name per permanent, one card per color pair, and "one you control, one you don't".
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>
#include <new>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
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

#define PERMANENT(path, name, cost, types, pt)                                                                         \
    {                                                                                                                  \
        path, "Name:" name "\nManaCost:" cost "\nTypes:" types "\n" pt                                                 \
    }
#define SPELL(path, name, text)                                                                                        \
    {                                                                                                                  \
        path, "Name:" name "\nManaCost:G\nTypes:Sorcery\n" text                                                        \
    }

const char *kScripts[][2] = {
    PERMANENT("imp", "Test Imp", "B", "Creature Imp", "PT:1/1\n"),
    PERMANENT("elf", "Test Elf", "G", "Creature Elf", "PT:1/1\n"),
    PERMANENT("bear", "Test Bear", "1 G", "Creature Bear", "PT:2/2\n"),
    PERMANENT("zombie", "Test Zombie", "1 B", "Creature Zombie", "PT:2/1\n"),
    PERMANENT("ogre", "Test Ogre", "2 R", "Creature Ogre", "PT:3/3\n"),
    PERMANENT("azor", "Test Azorius", "W U", "Creature Bird", "PT:2/2\n"),
    PERMANENT("senate", "Test Senator", "W U", "Creature Human", "PT:3/3\n"),
    PERMANENT("gruul", "Test Gruul", "R G", "Creature Beast", "PT:4/4\n"),
    // Moorland Rescuer's real dies-trigger shape, with a made-up name.
    PERMANENT("rescuer",
              "Test Rescuer",
              "5 W",
              "Creature Human Knight",
              "PT:4/4\n"
              "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
              "Execute$ TrigReturn | TriggerDescription$ When CARDNAME dies, return other creature cards.\n"
              "SVar:TrigReturn:DB$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | "
              "ChangeType$ Creature.YouOwn+Other | WithTotalPower$ Y | ChangeNum$ X | Hidden$ True | AnyNumber$ True | "
              "SubAbility$ DBExile\n"
              "SVar:DBExile:DB$ ChangeZone | Defined$ TriggeredNewCardLKICopy | Origin$ Graveyard | "
              "Destination$ Exile\n"
              "SVar:X:Count$ValidGraveyard Creature.YouOwn+Other\nSVar:Y:TriggeredCard$CardPower\n"),
    PERMANENT("forest", "Forest", "no cost", "Basic Land Forest", ""),
    PERMANENT("island", "Island", "no cost", "Basic Land Island", ""),
    SPELL("void",
          "Test Void",
          "A:SP$ ChooseCard | Defined$ Player | Choices$ Creature | Secretly$ True | Amount$ 1 | ControlAndNot$ True | "
          "Reveal$ True | SubAbility$ DBDestroy | Mandatory$ True\n"
          "SVar:DBDestroy:DB$ DestroyAll | ValidCards$ Creature.ChosenCard\n"),
    SPELL("judgment",
          "Test Judgment",
          "A:SP$ ChooseCard | Choices$ Creature | EachDifferentPower$ True | SubAbility$ DBDestroy\n"
          "SVar:DBDestroy:DB$ DestroyAll | ValidCards$ Creature.nonChosenCard\n"),
    SPELL("clarion",
          "Test Clarion",
          "A:SP$ ChooseCard | Defined$ You | Amount$ 5 | Mandatory$ True | Choices$ Permanent.YouCtrl | "
          "ChoiceZone$ Battlefield | SubAbility$ DBChangeZone\n"
          "SVar:DBChangeZone:DB$ ChangeZone | Origin$ Library | Destination$ Battlefield | Tapped$ True | "
          "ChangeType$ Card | SameNameAsEach$ ChosenCard\n"),
    SPELL("confront",
          "Test Confrontation",
          "A:SP$ ChooseCard | Defined$ Player | WithTotalPower$ 4 | Reveal$ True | SubAbility$ SacAllOthers\n"
          "SVar:SacAllOthers:DB$ SacrificeAll | ValidCards$ Creature.!ChosenCard\n"),
    SPELL("dicho",
          "Test Dichotomancy",
          "A:SP$ ChangeZone | ValidTgts$ Opponent | Origin$ Library | Destination$ Battlefield | ChangeType$ Card | "
          "GainControl$ True | SameNameAsEach$ Valid Permanent.nonLand+TargetedPlayerCtrl+tapped\n"),
    SPELL("chant",
          "Test Chant",
          "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Creature | "
          "SameNameAsEach$ Valid Creature.YouCtrl\n"),
    SPELL("landscape",
          "Test Landscape",
          "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Land.Basic | Tapped$ True | "
          "ChangeNum$ 2 | ShareLandType$ True\n"),
    SPELL("niv", "Test Niv", "A:SP$ Dig | DigNum$ 4 | Reveal$ True | ForEachColorPair$ True | RestRandomOrder$ True\n"),
    SPELL("rip",
          "Test Rip",
          "A:SP$ Dig | DigNum$ 4 | ChangeNum$ Any | WithDifferentPowers$ True | ChangeValid$ Creature,Vehicle | "
          "RestRandomOrder$ True | ForceRevealToController$ True\n"),
    SPELL("seasons",
          "Test Seasons",
          "A:SP$ ChangeZone | ChangeType$ Card.YouOwn | Hidden$ True | Origin$ Graveyard | Destination$ Hand | "
          "DifferentCMC$ True | ChangeNum$ X\nSVar:X:Count$ValidGraveyard Card.YouOwn\n"),
    SPELL("winter",
          "Test Delirium",
          "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Card.YouOwn | ChangeNum$ X | "
          "Hidden$ True | WithTotalCardTypes$ 2\nSVar:X:Count$ValidGraveyard Card.YouOwn\n"),
    SPELL("threats",
          "Test Threats",
          "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | ChangeNum$ 4 | "
          "DifferentPower$ True\n"),
    SPELL("vanguard",
          "Test Vanguard",
          "A:SP$ ChooseCard | MinAmount$ 0 | Amount$ Max | Choices$ Creature | WithDifferentPowers$ True | "
          "SubAbility$ DBPump\nSVar:DBPump:DB$ Pump | Defined$ ChosenCard | KW$ Double Strike\n"
          "SVar:Max:Count$Valid Creature$DifferentCardPower\n"),
};

const char *kForgeScripts[] = {
    "c/call_to_the_void.txt",   "c/celestial_judgment.txt",
    "c/clarion_ultimatum.txt",  "d/destined_confrontation.txt",
    "d/dichotomancy.txt",       "d/doubling_chant.txt",
    "m/moorland_rescuer.txt",   "m/myriad_landscape.txt",
    "n/niv_mizzet_reborn.txt",  "r/rip_spawn_hunter.txt",
    "s/seasons_past.txt",       "s/sigardas_vanguard.txt",
    "t/threats_undetected.txt", "w/winter_cynical_opportunist.txt",
};

std::string makeDeck(bool altTitles)
{
    DeckList deck;
    for (int i = 0; altTitles && i < 4; ++i) {
        deck.addCard("Test Cub", "main"); // Test Bear under another title
    }
    for (const char *name : {"Test Void", "Test Judgment", "Test Clarion", "Test Confrontation", "Test Dichotomancy",
                             "Test Chant", "Test Rescuer", "Test Landscape", "Test Niv", "Test Rip", "Test Seasons",
                             "Test Vanguard", "Test Delirium", "Test Threats"}) {
        deck.addCard(name, "main");
    }
    for (const char *name : {"Test Imp", "Test Elf", "Test Bear", "Test Zombie", "Test Ogre", "Test Azorius",
                             "Test Senator", "Test Gruul", "Forest", "Island"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class SetConstraintTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    bool altTitles = false; ///< Test Bear printed as "Test Cub" in every deck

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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck(altTitles));
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static QString zoneOf(const Server_Card *card)
    {
        return card->getZone()->getName();
    }

    static int countIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
    }

    /// Puts a @p name card on top of the library.
    static void onTop(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::GRAVE);
        ASSERT_NE(card, nullptr);
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, ZoneNames::GRAVE), {&move}, zone(player, ZoneNames::DECK), 0, 0),
                  Response::RespOk);
    }

    /// The question @p ges asks, as its responder gets it.
    static ServerInfo_Prompt promptOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext).prompt();
            }
        }
        return {};
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    /// How many options of the question in @p ges are labelled @p name.
    static int offered(const GameEventStorage &ges, const QString &name)
    {
        int n = 0;
        const ServerInfo_Prompt prompt = promptOf(ges);
        for (const auto &option : prompt.options()) {
            n += QString::fromStdString(option.label()) == name ? 1 : 0;
        }
        return n;
    }

    /// Answers the question in @p ges with one option per name in @p names; the next events replace @p ges.
    void pick(GameEventStorage &ges, const QStringList &names)
    {
        const ServerInfo_Prompt prompt = promptOf(ges);
        ASSERT_GT(prompt.options_size(), 0) << "no question; refusal: " << refusalOf(ges).toStdString();
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt.prompt_id());
        QSet<int> used;
        for (const QString &name : names) {
            int found = -1;
            for (int i = 0; i < prompt.options_size() && found < 0; ++i) {
                if (!used.contains(i) && QString::fromStdString(prompt.options(i).label()) == name) {
                    found = i;
                }
            }
            ASSERT_GE(found, 0) << "not offered: " << name.toStdString();
            used.insert(found);
            cmd.add_option(found);
        }
        Server_Player *responder = nullptr;
        for (Server_Player *player : players) {
            if (player->getPlayerId() == prompt.responder_player_id()) {
                responder = player;
            }
        }
        ASSERT_NE(responder, nullptr);
        std::destroy_at(&ges); // drop the answered question
        new (&ges) GameEventStorage();
        ResponseContainer rc(0);
        (void)responder->cmdPromptResponse(cmd, rc, ges);
    }

    Server_Card *cast(const QString &name, GameEventStorage &ges, Server_Player *target = nullptr)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        if (spell && target) {
            Command_CreateArrow cmd;
            cmd.set_start_player_id(players[0]->getPlayerId());
            cmd.set_start_zone(ZoneNames::STACK);
            cmd.set_start_card_id(spell->getId());
            cmd.set_target_player_id(target->getPlayerId());
            ResponseContainer rc(0);
            GameEventStorage arrowEvents;
            EXPECT_EQ(players[0]->cmdCreateArrow(cmd, rc, arrowEvents), Response::RespOk);
        }
        (void)resolve(players[0], spell, ges);
        return spell;
    }

    /// Moves @p creature to the graveyard and returns the dies trigger it offered on the stack.
    Server_Card *dieAndOfferTrigger(Server_Player *player, Server_Card *creature)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(creature->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        GameEventStorage ges;
        ResponseContainer rc(0);
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game); // the dies trigger is offered when the move's events reach the game
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        ADD_FAILURE() << "no dies trigger offered";
        return nullptr;
    }

    void undo()
    {
        GameEventStorage ges;
        ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    }
};

TEST_F(SetConstraintTest, RealForgeScriptsAreFullyRead)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *path : kForgeScripts) {
        QFile file(folder + "/" + path);
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(file.readAll()));
        const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
        QStringList reasons = support.vetoReasons;
        for (const rules::AbilitySupport &ability : support.abilities) {
            reasons += ability.reasons;
        }
        EXPECT_EQ(reasons.join(", ").toStdString(), "") << path;
    }
}

TEST_F(SetConstraintTest, ControlAndNotAsksForOneOfEach)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *ogre = put(players[1], "Test Ogre");
    Server_Card *imp = put(players[2], "Test Imp");
    Server_Card *elf = put(players[2], "Test Elf");
    GameEventStorage ges;
    cast("Test Void", ges);
    // A: own (only the bear: forced), then another player's creature
    EXPECT_EQ(offered(ges, "Test Bear"), 0);
    pick(ges, {"Test Ogre"});
    // B: own is forced; not own
    pick(ges, {"Test Bear"});
    // C: own, not own
    EXPECT_EQ(offered(ges, "Test Ogre"), 0);
    pick(ges, {"Test Imp"});
    pick(ges, {"Test Ogre"});
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE)) << refusalOf(ges).toStdString();
    EXPECT_EQ(zoneOf(ogre), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(elf), QString(ZoneNames::TABLE));
    undo();
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(ogre), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::TABLE));
}

TEST_F(SetConstraintTest, OneCreatureSurvivesForEachPower)
{
    startGame();
    Server_Card *imp = put(players[0], "Test Imp");
    Server_Card *elf = put(players[1], "Test Elf");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *zombie = put(players[1], "Test Zombie");
    Server_Card *ogre = put(players[2], "Test Ogre");
    GameEventStorage ges;
    cast("Test Judgment", ges);
    EXPECT_EQ(offered(ges, "Test Ogre"), 0) << "the only one with power 3 is kept without asking";
    pick(ges, {"Test Elf"});
    pick(ges, {"Test Bear"});
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::GRAVE)) << refusalOf(ges).toStdString();
    EXPECT_EQ(zoneOf(zombie), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(elf), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(ogre), QString(ZoneNames::TABLE));
    undo();
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(zombie), QString(ZoneNames::TABLE));
}

TEST_F(SetConstraintTest, OneSearchedCardPerChosenPermanentOfThatName)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear");
    put(p, "Test Bear");
    put(p, "Test Imp");
    put(p, "Forest");
    put(p, "Forest");
    GameEventStorage ges;
    cast("Test Clarion", ges);
    ASSERT_GT(offered(ges, "Test Bear"), 0) << refusalOf(ges).toStdString();
    EXPECT_EQ(offered(ges, "Test Ogre"), 0);
    EXPECT_EQ(promptOf(ges).min(), 0u);
    pick(ges, {"Test Imp", "Test Imp"});
    EXPECT_NE(refusalOf(ges).indexOf("share its name"), -1) << refusalOf(ges).toStdString();
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Test Imp"), 1);
    std::destroy_at(&ges); // drop the answered question
    new (&ges) GameEventStorage();
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCards().value(0);
    ASSERT_NE(spell, nullptr);
    (void)resolve(p, spell, ges);
    pick(ges, {"Test Bear", "Test Bear", "Test Imp", "Forest"});
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Test Bear"), 4) << refusalOf(ges).toStdString();
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Test Imp"), 2);
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Forest"), 3);
    undo();
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Test Bear"), 2);
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Test Imp"), 1);
}

TEST_F(SetConstraintTest, KeptCreaturesStayWithinTheTotalPower)
{
    startGame();
    Server_Card *first = put(players[0], "Test Bear");
    Server_Card *second = put(players[0], "Test Bear");
    Server_Card *imp = put(players[0], "Test Imp");
    Server_Card *ogre = put(players[1], "Test Ogre");
    Server_Card *gruul = put(players[1], "Test Gruul");
    GameEventStorage ges;
    Server_Card *spell = cast("Test Confrontation", ges);
    EXPECT_EQ(offered(ges, "Test Ogre"), 0) << "each player keeps their own creatures";
    pick(ges, {"Test Bear", "Test Bear", "Test Imp"});
    EXPECT_NE(refusalOf(ges).indexOf("total power 5"), -1) << refusalOf(ges).toStdString();
    std::destroy_at(&ges); // drop the answered question
    new (&ges) GameEventStorage();
    (void)resolve(players[0], spell, ges);
    pick(ges, {"Test Bear", "Test Bear"});
    pick(ges, {"Test Gruul"});
    EXPECT_EQ(zoneOf(first), QString(ZoneNames::TABLE)) << refusalOf(ges).toStdString();
    EXPECT_EQ(zoneOf(second), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(gruul), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(ogre), QString(ZoneNames::GRAVE));
    undo();
    EXPECT_EQ(zoneOf(imp), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(ogre), QString(ZoneNames::TABLE));
}

TEST_F(SetConstraintTest, SearchesTheOpponentForTheNamesOfTheirTappedPermanents)
{
    startGame();
    Server_Player *p = players[0];
    Server_Player *opp = players[1];
    put(opp, "Test Bear")->setTapped(true);
    put(opp, "Test Imp");
    GameEventStorage ges;
    cast("Test Dichotomancy", ges, opp);
    ASSERT_GT(offered(ges, "Test Bear"), 0) << refusalOf(ges).toStdString();
    EXPECT_EQ(offered(ges, "Test Imp"), 0);
    pick(ges, {"Test Bear"});
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Test Bear"), 1) << refusalOf(ges).toStdString();
    undo();
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Test Bear"), 0);
}

TEST_F(SetConstraintTest, OneSearchedCreaturePerCreatureControlled)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear");
    put(p, "Test Imp");
    GameEventStorage ges;
    Server_Card *spell = cast("Test Chant", ges);
    ASSERT_GT(offered(ges, "Test Bear"), 1) << refusalOf(ges).toStdString();
    pick(ges, {"Test Bear", "Test Bear"});
    EXPECT_NE(refusalOf(ges).indexOf("share its name"), -1) << refusalOf(ges).toStdString();
    std::destroy_at(&ges); // drop the answered question
    new (&ges) GameEventStorage();
    (void)resolve(p, spell, ges);
    pick(ges, {"Test Bear", "Test Imp"});
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Test Bear"), 2) << refusalOf(ges).toStdString();
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Test Imp"), 2);
    undo();
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Test Bear"), 1);
}

// #4302: SameNameAsEach$ matches a card's printings by its real name, whichever of them is on the battlefield.
TEST_F(SetConstraintTest, AnAlternateTitleSharesItsNameWithTheRealCard)
{
    server.library.addEdition("1 C Test Bear @Some Artist ${\"flavorName\": \"Test Cub\"}\n");
    altTitles = true;
    startGame();
    // Player 0 controls one title and finds the other; the opponent's library is searched the other way round.
    put(players[0], "Test Cub");
    GameEventStorage ges;
    cast("Test Chant", ges);
    EXPECT_GT(offered(ges, "Test Cub"), 0) << refusalOf(ges).toStdString();
    EXPECT_EQ(offered(ges, "Test Imp"), 0) << "a different card doesn't share the name";
    pick(ges, {"Test Bear"});
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Bear"), 1) << refusalOf(ges).toStdString();

    put(players[1], "Test Bear")->setTapped(true);
    GameEventStorage other;
    cast("Test Dichotomancy", other, players[1]);
    EXPECT_GT(offered(other, "Test Bear"), 0) << refusalOf(other).toStdString();
    EXPECT_EQ(offered(other, "Test Imp"), 0);
    pick(other, {"Test Cub"});
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Cub"), 2) << refusalOf(other).toStdString();
}

TEST_F(SetConstraintTest, ACopiedPermanentLeavesTheReferencedNamesUnknown)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear")->setCopyOf("Test Imp"); // a Clone-style copy: its name is the copied card's
    put(p, "Test Imp");
    GameEventStorage ges;
    cast("Test Chant", ges);
    EXPECT_NE(refusalOf(ges).indexOf("can't tell which permanents"), -1) << refusalOf(ges).toStdString();
    EXPECT_EQ(offered(ges, "Test Imp"), 0);
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Test Imp"), 1);
}

TEST_F(SetConstraintTest, ReturnsCreaturesWithinTheTotalPower)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear", ZoneNames::GRAVE);
    Server_Card *zombie = put(p, "Test Zombie", ZoneNames::GRAVE);
    Server_Card *ogre = put(p, "Test Ogre", ZoneNames::GRAVE);
    Server_Card *rescuer = put(p, "Test Rescuer");
    GameEventStorage ges;
    Server_Card *trigger = dieAndOfferTrigger(p, rescuer);
    ASSERT_NE(trigger, nullptr);
    (void)resolve(p, trigger, ges);
    // The creature that just died is "other" than itself (CR 400.7): it is not offered, nor counted for the limit.
    EXPECT_GT(offered(ges, "Test Bear"), 0) << refusalOf(ges).toStdString();
    EXPECT_EQ(offered(ges, "Test Rescuer"), 0);
    EXPECT_EQ(promptOf(ges).max(), 3u);
    pick(ges, {"Test Bear", "Test Ogre"});
    EXPECT_NE(refusalOf(ges).indexOf("total power 5"), -1) << refusalOf(ges).toStdString();
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
    std::destroy_at(&ges); // drop the answered question
    new (&ges) GameEventStorage();
    (void)resolve(p, trigger, ges);
    pick(ges, {"Test Bear", "Test Zombie"});
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::TABLE)) << refusalOf(ges).toStdString();
    EXPECT_EQ(zoneOf(zombie), QString(ZoneNames::TABLE));
    EXPECT_EQ(zoneOf(ogre), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(rescuer), QString(ZoneNames::EXILE));
    undo();
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
    EXPECT_EQ(zoneOf(rescuer), QString(ZoneNames::GRAVE));
}

TEST_F(SetConstraintTest, SearchedLandsShareALandType)
{
    startGame();
    Server_Player *p = players[0];
    GameEventStorage ges;
    Server_Card *spell = cast("Test Landscape", ges);
    pick(ges, {"Forest", "Island"});
    EXPECT_NE(refusalOf(ges).indexOf("share a land type"), -1) << refusalOf(ges).toStdString();
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Forest"), 0);
    std::destroy_at(&ges); // drop the answered question
    new (&ges) GameEventStorage();
    (void)resolve(p, spell, ges);
    pick(ges, {"Forest", "Forest"});
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Forest"), 2) << refusalOf(ges).toStdString();
    undo();
    EXPECT_EQ(countIn(p, ZoneNames::TABLE, "Forest"), 0);
}

TEST_F(SetConstraintTest, DigTakesOneCardOfEachColorPair)
{
    startGame();
    Server_Player *p = players[0];
    onTop(p, "Test Imp");
    onTop(p, "Test Gruul");
    onTop(p, "Test Senator");
    onTop(p, "Test Azorius");
    GameEventStorage ges;
    Server_Card *spell = cast("Test Niv", ges);
    EXPECT_EQ(offered(ges, "Test Imp"), 0) << refusalOf(ges).toStdString();
    EXPECT_EQ(promptOf(ges).min(), 2u);
    pick(ges, {"Test Azorius", "Test Senator"});
    EXPECT_NE(refusalOf(ges).indexOf("color pair"), -1) << refusalOf(ges).toStdString();
    std::destroy_at(&ges); // drop the answered question
    new (&ges) GameEventStorage();
    (void)resolve(p, spell, ges);
    pick(ges, {"Test Senator", "Test Gruul"});
    EXPECT_EQ(countIn(p, ZoneNames::HAND, "Test Senator"), 1) << refusalOf(ges).toStdString();
    EXPECT_EQ(countIn(p, ZoneNames::HAND, "Test Gruul"), 1);
    undo();
    EXPECT_EQ(zone(p, ZoneNames::DECK)->getCards().first()->getName(), QString("Test Azorius"));
}

TEST_F(SetConstraintTest, DigTakesCreaturesWithDifferentPowers)
{
    startGame();
    Server_Player *p = players[0];
    onTop(p, "Forest");
    onTop(p, "Test Ogre");
    onTop(p, "Test Zombie");
    onTop(p, "Test Bear");
    const int inHand = countIn(p, ZoneNames::HAND, "Test Bear");
    GameEventStorage ges;
    Server_Card *spell = cast("Test Rip", ges);
    pick(ges, {"Test Bear", "Test Zombie"});
    EXPECT_NE(refusalOf(ges).indexOf("different powers"), -1) << refusalOf(ges).toStdString();
    std::destroy_at(&ges); // drop the answered question
    new (&ges) GameEventStorage();
    (void)resolve(p, spell, ges);
    pick(ges, {"Test Bear", "Test Ogre"});
    EXPECT_EQ(countIn(p, ZoneNames::HAND, "Test Bear"), inHand + 1) << refusalOf(ges).toStdString();
    undo();
    EXPECT_EQ(countIn(p, ZoneNames::HAND, "Test Bear"), inHand);
}

TEST_F(SetConstraintTest, ReturnsCardsWithDifferentManaValues)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear", ZoneNames::GRAVE);
    put(p, "Test Zombie", ZoneNames::GRAVE);
    Server_Card *ogre = put(p, "Test Ogre", ZoneNames::GRAVE);
    const int inHand = countIn(p, ZoneNames::HAND, "Test Ogre");
    GameEventStorage ges;
    Server_Card *spell = cast("Test Seasons", ges);
    pick(ges, {"Test Bear", "Test Zombie"});
    EXPECT_NE(refusalOf(ges).indexOf("different mana values"), -1) << refusalOf(ges).toStdString();
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
    std::destroy_at(&ges); // drop the answered question
    new (&ges) GameEventStorage();
    (void)resolve(p, spell, ges);
    pick(ges, {"Test Bear", "Test Ogre"});
    EXPECT_EQ(countIn(p, ZoneNames::HAND, "Test Ogre"), inHand + 1) << refusalOf(ges).toStdString();
    undo();
    EXPECT_EQ(countIn(p, ZoneNames::GRAVE, "Test Ogre"), 1);
    EXPECT_EQ(countIn(p, ZoneNames::GRAVE, "Test Bear"), 1);
    (void)ogre;
}

TEST_F(SetConstraintTest, ChosenCreaturesHaveDifferentPowers)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Bear");
    put(p, "Test Zombie");
    put(players[1], "Test Ogre");
    GameEventStorage ges;
    Server_Card *spell = cast("Test Vanguard", ges);
    ASSERT_GT(offered(ges, "Test Bear"), 0) << refusalOf(ges).toStdString();
    EXPECT_EQ(promptOf(ges).min(), 0u);
    EXPECT_EQ(promptOf(ges).max(), 2u);
    pick(ges, {"Test Bear", "Test Zombie"});
    EXPECT_NE(refusalOf(ges).indexOf("different powers"), -1) << refusalOf(ges).toStdString();
    std::destroy_at(&ges); // drop the answered question
    new (&ges) GameEventStorage();
    (void)resolve(p, spell, ges);
    pick(ges, {"Test Bear", "Test Ogre"});
    EXPECT_EQ(refusalOf(ges), QString());
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 0);
    undo();
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(SetConstraintTest, ExilesCardsOnlyWithEnoughCardTypes)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear", ZoneNames::GRAVE);
    put(p, "Forest", ZoneNames::GRAVE);
    GameEventStorage ges;
    Server_Card *spell = cast("Test Delirium", ges);
    pick(ges, {"Test Bear"});
    EXPECT_NE(refusalOf(ges).indexOf("card types"), -1) << refusalOf(ges).toStdString();
    EXPECT_EQ(zoneOf(bear), QString(ZoneNames::GRAVE));
    std::destroy_at(&ges); // drop the answered question
    new (&ges) GameEventStorage();
    (void)resolve(p, spell, ges);
    pick(ges, {"Test Bear", "Forest"});
    EXPECT_EQ(countIn(p, ZoneNames::EXILE, "Test Bear"), 1) << refusalOf(ges).toStdString();
    EXPECT_EQ(countIn(p, ZoneNames::EXILE, "Forest"), 1);
    undo();
    EXPECT_EQ(countIn(p, ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(countIn(p, ZoneNames::GRAVE, "Forest"), 1);
}

TEST_F(SetConstraintTest, SearchedCreaturesHaveDifferentPowers)
{
    startGame();
    Server_Player *p = players[0];
    const int bears = countIn(p, ZoneNames::HAND, "Test Bear");
    GameEventStorage ges;
    Server_Card *spell = cast("Test Threats", ges);
    pick(ges, {"Test Bear", "Test Zombie"});
    EXPECT_NE(refusalOf(ges).indexOf("different powers"), -1) << refusalOf(ges).toStdString();
    EXPECT_EQ(countIn(p, ZoneNames::HAND, "Test Bear"), bears);
    std::destroy_at(&ges); // drop the answered question
    new (&ges) GameEventStorage();
    (void)resolve(p, spell, ges);
    pick(ges, {"Test Bear", "Test Ogre"});
    EXPECT_EQ(countIn(p, ZoneNames::HAND, "Test Bear"), bears + 1) << refusalOf(ges).toStdString();
    undo();
    EXPECT_EQ(countIn(p, ZoneNames::HAND, "Test Bear"), bears);
}

// Forms the server would have to guess at stay refused at parse time.
TEST(SetConstraintSupport, UnreadFormsStayRefused)
{
    const std::pair<const char *, const char *> forms[] = {
        {"A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Card.YouOwn | Hidden$ True | "
         "Mandatory$ True | DifferentCMC$ True | ChangeNum$ 2\n",
         "param:ChangeZone.DifferentCMC"},
        {"A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Card | ChangeNum$ 2 | "
         "SameNameAsEach$ Valid Creature.YouCtrl\n",
         "param:ChangeZone.SameNameAsEach"},
        {"A:SP$ Dig | DigNum$ 4 | ChangeNum$ 2 | WithDifferentPowers$ True\n", "param:Dig.WithDifferentPowers"},
        {"A:SP$ Dig | DigNum$ 4 | ForEachColorPair$ True | ChangeValid$ Creature\n", "param:Dig.ForEachColorPair"},
    };
    for (const auto &[ability, reason] : forms) {
        const rules::CardScript script = rules::CardScript::parse(
            QStringLiteral("Name:Probe\nManaCost:1\nTypes:Sorcery\n") + QString::fromUtf8(ability));
        const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
        QStringList reasons = support.vetoReasons;
        for (const rules::AbilitySupport &one : support.abilities) {
            reasons += one.reasons;
        }
        EXPECT_TRUE(reasons.contains(QLatin1String(reason))) << ability << reasons.join(", ").toStdString();
    }
}

} // namespace
