/** @file train_t5a_remember_zone_move_producers_a_test.cpp
 *  @brief t5a-remember-zone-move-producers-a: link-memory producers on ChangeZone(All) and Play
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // ForgetOtherRemembered: the Dig remembers a card, then the sweep drops it and remembers only the hand it shuffles
    // into the library.
    {"whirl",
     "Name:Test Whirl\nManaCost:2 U\nTypes:Sorcery\n"
     "A:SP$ Dig | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ True | "
     "SubAbility$ DBWhirl\n"
     "SVar:DBWhirl:DB$ ChangeZoneAll | Defined$ You | Origin$ Hand | Destination$ Library | LibraryPosition$ -1 | "
     "RememberChanged$ True | ForgetOtherRemembered$ True | Shuffle$ True | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    // RememberLKI: the sweep remembers the permanents it moves.
    {"argosy",
     "Name:Test Argosy\nManaCost:4\nTypes:Artifact\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Graveyard | RememberLKI$ True | "
     "SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    // ForgetChanged: the cards are remembered, then dropped, so the later sweep moves nothing back.
    {"muse",
     "Name:Test Muse\nManaCost:3 U\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Card | Origin$ Graveyard | Destination$ Exile | RememberChanged$ True | "
     "ForgetChanged$ True | SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Exile | Destination$ Hand\n"},
    // RememberLKI on a battlefield pick: the picked permanents are remembered.
    {"arch", "Name:Test Arch\nManaCost:2\nTypes:Sorcery\n"
             "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Hand | Hidden$ True | "
             "ChangeType$ Creature.YouCtrl | ChangeNum$ 2 | Mandatory$ True | RememberLKI$ True | SubAbility$ DBGain\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    // RememberLKI on a remembered move.
    {"returner",
     "Name:Test Returner\nManaCost:2 U\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Graveyard | "
     "RememberChanged$ True | SubAbility$ DBExile\n"
     "SVar:DBExile:DB$ ChangeZone | Defined$ Remembered | Origin$ Graveyard | Destination$ Exile | "
     "RememberLKI$ True | SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Remembered$Amount\n"},
    // Imprint on an exile pick: the picked card stays on the source and feeds Count$ImprintedSize.
    {"imprinter",
     "Name:Test Imprinter\nManaCost:2 W\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Exile | Destination$ Battlefield | Imprint$ True | ChangeType$ Creature | "
     "Hidden$ True | Mandatory$ True | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Count$ImprintedSize\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name :
         {"Test Whirl", "Test Argosy", "Test Muse", "Test Arch", "Test Returner", "Test Imprinter"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class TrainT5aRememberZoneMoveProducersATest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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
            cmd.set_deck(makeDeck());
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

    static QString noticeText(const GameEventStorage &ges)
    {
        QStringList out;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                out.append(QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason()));
            }
        }
        return out.join(QLatin1String("; "));
    }
};

TEST_F(TrainT5aRememberZoneMoveProducersATest, ForgetOtherRememberedKeepsOnlyTheMovedCards)
{
    startGame();
    Server_Player *caster = players[0];
    put(caster, "Test Bear", ZoneNames::HAND);
    put(caster, "Test Bear", ZoneNames::HAND);
    const int hand = zone(caster, ZoneNames::HAND)->getCards().size();
    const int life = caster->getCounters().value(0)->getCount();
    Server_Card *spell = put(caster, "Test Whirl", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    // The card the Dig remembered first is dropped: only the hand the sweep moved counts.
    EXPECT_EQ(caster->getCounters().value(0)->getCount(), life + hand);
    EXPECT_EQ(zone(caster, ZoneNames::HAND)->getCards().size(), 0);
}

TEST_F(TrainT5aRememberZoneMoveProducersATest, RememberLKIOnASweepFeedsTheLaterLink)
{
    startGame();
    Server_Player *caster = players[0];
    put(caster, "Test Bear", ZoneNames::TABLE);
    put(caster, "Test Bear", ZoneNames::TABLE);
    const int life = caster->getCounters().value(0)->getCount();
    Server_Card *spell = put(caster, "Test Argosy", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(caster->getCounters().value(0)->getCount(), life + 2);
    const auto bearsIn = [&](const char *zoneName) {
        int n = 0;
        for (const Server_Card *c : zone(caster, zoneName)->getCards()) {
            n += c->getName() == QLatin1String("Test Bear") ? 1 : 0;
        }
        return n;
    };
    ASSERT_EQ(bearsIn(ZoneNames::GRAVE), 2);
    // The whole resolve is one undo.
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(caster, undone), Response::RespOk);
    EXPECT_EQ(caster->getCounters().value(0)->getCount(), life);
    EXPECT_EQ(zone(caster, ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(bearsIn(ZoneNames::GRAVE), 0);
}

TEST_F(TrainT5aRememberZoneMoveProducersATest, ForgetChangedDropsTheMovedCards)
{
    startGame();
    Server_Player *caster = players[0];
    put(caster, "Test Bear", ZoneNames::GRAVE);
    put(caster, "Test Bear", ZoneNames::GRAVE);
    const int hand = zone(caster, ZoneNames::HAND)->getCards().size();
    Server_Card *spell = put(caster, "Test Muse", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    ASSERT_EQ(zone(caster, ZoneNames::EXILE)->getCards().size(), 2);
    // Forgotten after the move: the later sweep found nothing to return.
    EXPECT_EQ(zone(caster, ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(TrainT5aRememberZoneMoveProducersATest, RememberLKIOnABattlefieldPickIsRead)
{
    startGame();
    Server_Player *caster = players[0];
    put(caster, "Test Bear", ZoneNames::TABLE);
    put(caster, "Test Bear", ZoneNames::TABLE);
    const int hand = zone(caster, ZoneNames::HAND)->getCards().size();
    const int life = caster->getCounters().value(0)->getCount();
    Server_Card *spell = put(caster, "Test Arch", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(zone(caster, ZoneNames::HAND)->getCards().size(), hand + 2);
    EXPECT_EQ(caster->getCounters().value(0)->getCount(), life + 2);
}

TEST_F(TrainT5aRememberZoneMoveProducersATest, RememberLKIOnARememberedMoveIsRead)
{
    startGame();
    Server_Player *caster = players[0];
    put(caster, "Test Bear", ZoneNames::TABLE);
    put(caster, "Test Bear", ZoneNames::TABLE);
    const int life = caster->getCounters().value(0)->getCount();
    Server_Card *spell = put(caster, "Test Returner", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    EXPECT_EQ(zone(caster, ZoneNames::EXILE)->getCards().size(), 2);
    EXPECT_EQ(caster->getCounters().value(0)->getCount(), life + 2);
}

TEST_F(TrainT5aRememberZoneMoveProducersATest, ImprintOnAnExilePickFeedsCountImprintedSize)
{
    startGame();
    Server_Player *caster = players[0];
    put(caster, "Test Bear", ZoneNames::EXILE);
    const int life = caster->getCounters().value(0)->getCount();
    Server_Card *spell = put(caster, "Test Imprinter", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk) << noticeText(ges).toStdString();
    // The exiled bear entered the battlefield and stayed imprinted on the source.
    EXPECT_EQ(caster->getCounters().value(0)->getCount(), life + 1);
}

} // namespace
