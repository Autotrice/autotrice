#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    void sendProtocolItem(const GameEventContainer &item) override
    {
        for (const GameEvent &event : item.event_list()) {
            sent.append(event);
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QList<GameEvent> sent;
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
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact\n"},
    {"leaf", "Name:Test Leaf\nManaCost:G\nTypes:Sorcery\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"enchantment", "Name:Test Enchantment\nManaCost:1 W\nTypes:Enchantment\n"},
    {"enchbear", "Name:Test Ench Bear\nManaCost:1 W\nTypes:Enchantment Creature Bear\nPT:2/2\n"},
    {"desert", "Name:Test Desert\nTypes:Land Desert\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"dryad", "Name:Test Dryad\nTypes:Land Creature Forest Dryad\nPT:1/1\n"},
    {"walker", "Name:Test Walker\nManaCost:2 U\nTypes:Planeswalker Jace\nLoyalty:4\n"},
    {"serum", "Name:Test Serum\nManaCost:U\nTypes:Sorcery\n"
              "A:SP$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBScry\n"
              "SVar:DBScry:DB$ Scry | ScryNum$ 2\n"},
    {"nightmares",
     "Name:Test Nightmares\nManaCost:2 B B\nTypes:Instant\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | SubAbility$ DBScry\n"
     "SVar:DBScry:DB$ Scry | ConditionPresent$ Enchantment.YouCtrl | ScryNum$ 2\n"},
    {"recoil", "Name:Test Recoil\nManaCost:1 U\nTypes:Instant\n"
               "A:SP$ ChangeZone | ValidTgts$ Permanent.nonLand | Origin$ Battlefield | Destination$ Hand | "
               "SubAbility$ DBScry\n"
               "SVar:DBScry:DB$ Scry | ScryNum$ 1 | ConditionDefined$ Targeted | ConditionPresent$ Card.cmcLE2\n"},
    {"recoiluntap",
     "Name:Test Recoil Untapped\nManaCost:1 U\nTypes:Instant\n"
     "A:SP$ ChangeZone | ValidTgts$ Permanent.nonLand | Origin$ Battlefield | Destination$ Hand | "
     "SubAbility$ DBScry\n"
     "SVar:DBScry:DB$ Scry | ScryNum$ 1 | ConditionDefined$ Targeted | ConditionPresent$ Card.untapped\n"},
    {"fording", "Name:Test Fording\nManaCost:1 U\nTypes:Instant\n"
                "A:SP$ ChangeZone | ValidTgts$ Permanent.nonLand | Origin$ Battlefield | Destination$ Hand | "
                "SubAbility$ DBSurveil\n"
                "SVar:DBSurveil:DB$ Surveil | Amount$ 1 | ConditionPresent$ Desert.YouCtrl | ConditionCompare$ GE1\n"},
    {"smallpox", "Name:Test Smallpox\nManaCost:B B\nTypes:Sorcery\n"
                 "A:SP$ LoseLife | Defined$ Player | LifeAmount$ 1 | SubAbility$ DBDiscard\n"
                 "SVar:DBDiscard:DB$ Discard | Mode$ TgtChoose | Defined$ Player | SubAbility$ DBSacCreature\n"
                 "SVar:DBSacCreature:DB$ Sacrifice | SacValid$ Creature | Defined$ Player | SubAbility$ DBSacLand\n"
                 "SVar:DBSacLand:DB$ Sacrifice | SacValid$ Land | Defined$ Player\n"},
    {"deathcloud",
     "Name:Test Death Cloud\nManaCost:X B B B\nTypes:Sorcery\n"
     "A:SP$ LoseLife | Defined$ Player | LifeAmount$ X | SubAbility$ DBDiscard\n"
     "SVar:DBDiscard:DB$ Discard | NumCards$ X | Mode$ TgtChoose | Defined$ Player | SubAbility$ DBSacCreature\n"
     "SVar:DBSacCreature:DB$ Sacrifice | Amount$ X | SacValid$ Creature | Defined$ Player | SubAbility$ DBSacLand\n"
     "SVar:DBSacLand:DB$ Sacrifice | Amount$ X | SacValid$ Land | Defined$ Player\n"
     "SVar:X:Count$xPaid\n"},
    {"blightning",
     "Name:Test Blightning\nManaCost:1 B R\nTypes:Sorcery\n"
     "A:SP$ DealDamage | ValidTgts$ Player,Planeswalker | NumDmg$ 3 | SubAbility$ DBDiscard\n"
     "SVar:DBDiscard:DB$ Discard | Defined$ TargetedPlayer | NumCards$ 2 | Mode$ TgtChoose | SubAbility$ DBDiscard2\n"
     "SVar:DBDiscard2:DB$ Discard | Defined$ TargetedController | NumCards$ 2 | Mode$ TgtChoose\n"},
    {"traillife",
     "Name:Test Trailing Life\nManaCost:1 U B\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | ValidTgts$ Permanent | Origin$ Battlefield | Destination$ Hand | SubAbility$ DBPick\n"
     "SVar:DBPick:DB$ Discard | Defined$ TargetedOwner | NumCards$ 1 | Mode$ TgtChoose | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | LifeAmount$ 3\n"},
    {"drawdisgain", "Name:Test Draw Dis Gain\nManaCost:1 U\nTypes:Sorcery\n"
                    "A:SP$ Draw | NumCards$ 2 | SubAbility$ DBPick\n"
                    "SVar:DBPick:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | SubAbility$ DBGain\n"
                    "SVar:DBGain:DB$ GainLife | LifeAmount$ 3\n"},
    // Picks after an earlier step that remember what they took: the gate counts the cards of both.
    {"twicediscard", "Name:Test Twice Discard\nManaCost:1 U\nTypes:Sorcery\n"
                     "A:SP$ Draw | NumCards$ 2 | SubAbility$ DBFirst\n"
                     "SVar:DBFirst:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | "
                     "RememberDiscarded$ True | SubAbility$ DBSecond\n"
                     "SVar:DBSecond:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | "
                     "RememberDiscarded$ True | SubAbility$ DBGain\n"
                     "SVar:DBGain:DB$ GainLife | LifeAmount$ 3 | ConditionCheckSVar$ Count | "
                     "ConditionSVarCompare$ GE2\nSVar:Count:Remembered$Amount\n"},
    // Remembered cards that are in a library when the resolve pauses.
    {"millback", "Name:Test Mill Back\nManaCost:1 U\nTypes:Sorcery\n"
                 "A:SP$ Mill | NumCards$ 2 | Defined$ You | RememberMilled$ True | SubAbility$ DBBack\n"
                 "SVar:DBBack:DB$ ChangeZoneAll | ChangeType$ Card.YouOwn | Origin$ Graveyard | Destination$ Library | "
                 "LibraryPosition$ -1 | RandomOrder$ True | SubAbility$ DBPick\n"
                 "SVar:DBPick:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | SubAbility$ DBGain\n"
                 "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Remembered$CardManaCost\n"},
    // A sought card goes back to the library before the pause, and is sought again after it.
    {"seekagain", "Name:Test Seek Again\nManaCost:1 U\nTypes:Sorcery\n"
                  "A:SP$ Seek | Type$ Planeswalker | RememberFound$ True | SubAbility$ DBBack\n"
                  "SVar:DBBack:DB$ ChangeZone | Defined$ Remembered | Origin$ Hand | Destination$ Library | "
                  "LibraryPosition$ -1 | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | NumCards$ 2 | SubAbility$ DBPick\n"
                  "SVar:DBPick:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | SubAbility$ DBSeek\n"
                  "SVar:DBSeek:DB$ Seek | Type$ Planeswalker\n"},
    {"bouncediscard", "Name:Test Bounce Discard\nManaCost:1 U\nTypes:Sorcery\n"
                      "A:SP$ ChangeZone | ValidTgts$ Permanent | Origin$ Battlefield | Destination$ Hand | "
                      "SubAbility$ DBPick\n"
                      "SVar:DBPick:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | "
                      "RememberDiscarded$ True | SubAbility$ DBGain\n"
                      "SVar:DBGain:DB$ GainLife | LifeAmount$ X\nSVar:X:Remembered$CardManaCost\n"},
    {"tokensacscry",
     "Name:Test Token Sac Scry\nManaCost:1 B\nTypes:Sorcery\n"
     "A:SP$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | TokenOwner$ You | SubAbility$ DBSac\n"
     "SVar:DBSac:DB$ Sacrifice | Defined$ You | SacValid$ Creature | Amount$ 1 | SubAbility$ DBScry\n"
     "SVar:DBScry:DB$ Scry | ScryNum$ 1\n"},
    // T8-592: a Destroy$ True sacrifice after an earlier step pauses and destroys the pick (Burning of Xinye).
    {"destroysac", "Name:Test Destroy Sac\nManaCost:2 R\nTypes:Sorcery\n"
                   "A:SP$ GainLife | LifeAmount$ 2 | SubAbility$ DBSac\n"
                   "SVar:DBSac:DB$ Sacrifice | Defined$ You | SacValid$ Land | Amount$ 1 | Destroy$ True\n"},
    // #2646: the targeted player picks a creature that is destroyed (Imperial Edict).
    {"destroyedict", "Name:Test Destroy Edict\nManaCost:1 B\nTypes:Sorcery\n"
                     "A:SP$ Sacrifice | ValidTgts$ Opponent | SacValid$ Creature | Destroy$ True\n"},
    {"stoneguard", "Name:Test Stoneguard\nManaCost:2 W\nTypes:Creature Golem\nPT:2/2\nK:Indestructible\n"},
    {"mourner",
     "Name:Test Mourner\nManaCost:1 B\nTypes:Creature Spirit\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | LifeAmount$ 5\n"},
    // T8-592: the second discard names the first link's targeted player (Rakdos Augermage).
    {"parentdiscard", "Name:Test Parent Discard\nManaCost:B R\nTypes:Sorcery\n"
                      "A:SP$ Discard | Defined$ You | ValidTgts$ Opponent | NumCards$ 1 | Mode$ RevealTgtChoose | "
                      "SubAbility$ DBDiscard\n"
                      "SVar:DBDiscard:DB$ Discard | Defined$ ParentTarget | NumCards$ 1 | Mode$ RevealYouChoose\n"},
    // T8-592: the sacrifice names the first link's targeted player, who picks what to sacrifice.
    {"parentsac", "Name:Test Parent Sac\nManaCost:2 B\nTypes:Sorcery\n"
                  "A:SP$ GainLife | LifeAmount$ 2 | ValidTgts$ Opponent | SubAbility$ DBSac\n"
                  "SVar:DBSac:DB$ Sacrifice | Defined$ ParentTarget | SacValid$ Creature | Amount$ 1\n"},
    // T8-592: only one Clash branch runs, so the Otherwise discard pauses on its own (Pulling Teeth).
    {"clashdiscard", "Name:Test Clash Discard\nManaCost:2 B\nTypes:Sorcery\n"
                     "A:SP$ Clash | ValidTgts$ Opponent | WinSubAbility$ DBWin | OtherwiseSubAbility$ DBLose\n"
                     "SVar:DBWin:DB$ Discard | Defined$ Targeted | NumCards$ 2 | Mode$ TgtChoose\n"
                     "SVar:DBLose:DB$ Discard | Defined$ Targeted | NumCards$ 1 | Mode$ TgtChoose\n"},
    {"witness",
     "Name:Test Witness\nManaCost:1 W\nTypes:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"watcher", "Name:Test Watcher\nManaCost:1 U\nTypes:Enchantment\n"
                "T:Mode$ Scry | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigGain\n"
                "SVar:TrigGain:DB$ GainLife | LifeAmount$ 2\n"},
    {"scrydmg", "Name:Test Scry Dmg\nManaCost:1 U R\nTypes:Sorcery\n"
                "A:SP$ Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBScry\n"
                "SVar:DBScry:DB$ Scry | ScryNum$ 1 | SubAbility$ DBDmg\n"
                "SVar:DBDmg:DB$ DealDamage | ValidTgts$ Creature | TargetMin$ 1 | TargetMax$ 2 | NumDmg$ 2\n"},
    {"remgrave",
     "Name:Test Rem Grave\nManaCost:2 B\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | Destination$ Exile | RememberChanged$ True | "
     "SubAbility$ DBScry\n"
     "SVar:DBScry:DB$ Scry | ScryNum$ 1 | SubAbility$ DBRet\n"
     "SVar:DBRet:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield\n"},
    {"remsteal",
     "Name:Test Rem Steal\nManaCost:3 B\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | Destination$ Battlefield | GainControl$ True | "
     "RememberChanged$ True | SubAbility$ DBScry\n"
     "SVar:DBScry:DB$ Scry | ScryNum$ 1 | SubAbility$ DBPump\n"
     "SVar:DBPump:DB$ Pump | Defined$ Remembered | NumAtt$ +2 | NumDef$ +2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const auto &[path, _text] : kScripts) {
        (void)path;
    }
    for (const char *name : {"Test Bear",          "Test Rock",           "Test Twice Discard",
                             "Test Mill Back",     "Test Seek Again",     "Test Bounce Discard",
                             "Test Leaf",          "Test Enchantment",    "Test Ench Bear",
                             "Test Desert",        "Test Forest",         "Test Dryad",
                             "Test Walker",        "Test Serum",          "Test Nightmares",
                             "Test Recoil",        "Test Fording",        "Test Smallpox",
                             "Test Death Cloud",   "Test Blightning",     "Test Trailing Life",
                             "Test Draw Dis Gain", "Test Token Sac Scry", "Test Witness",
                             "Test Destroy Sac",   "Test Parent Discard", "Test Parent Sac",
                             "Test Clash Discard", "Test Watcher",        "Test Recoil Untapped",
                             "Test Scry Dmg",      "Test Rem Grave",      "Test Rem Steal",
                             "Test Destroy Edict", "Test Stoneguard",     "Test Mourner"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class F17PauseMultiTest : public ::testing::Test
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
        server.library.addTokenScript(
            "g_1_1_snake_test", "Name:Snake Token\nManaCost:no cost\nTypes:Creature Snake\nPT:1/1\nColors:green\n");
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
        for (int i = 0; i < 3; ++i) {
            clearHand(players[i]);
            clearTable(players[i]);
        }
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static QStringList names(Server_Player *player, const char *zoneName)
    {
        QStringList out;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            out.append(card->getName());
        }
        return out;
    }

    static QList<int> ids(Server_Player *player, const char *zoneName)
    {
        QList<int> out;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            out.append(card->getId());
        }
        return out;
    }

    static Server_Card *named(Server_Player *player, const char *zoneName, const QString &cardName)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == cardName) {
                return card;
            }
        }
        return nullptr;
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

    void clearHand(Server_Player *player)
    {
        GameEventStorage ges;
        while (!zone(player, ZoneNames::HAND)->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(zone(player, ZoneNames::HAND)->getCards().first()->getId());
            EXPECT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::HAND), {&move}, zone(player, ZoneNames::DECK), -1, 0),
                Response::RespOk);
        }
    }

    void clearTable(Server_Player *player)
    {
        GameEventStorage ges;
        while (!zone(player, ZoneNames::TABLE)->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(zone(player, ZoneNames::TABLE)->getCards().first()->getId());
            EXPECT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::TABLE), {&move}, zone(player, ZoneNames::DECK), -1, 0),
                Response::RespOk);
        }
    }

    static Response::ResponseCode run(Server_Player *player, const GameCommand &cmd, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->processGameCommand(cmd, rc, ges);
        ges.sendToGame(player->getGame());
        return code;
    }

    static Response::ResponseCode arrow(Server_Player *from, Server_Card *source, Server_Card *target)
    {
        GameCommand cmd;
        auto *a = cmd.MutableExtension(Command_CreateArrow::ext);
        a->set_start_player_id(from->getPlayerId());
        a->set_start_zone(ZoneNames::STACK);
        a->set_start_card_id(source->getId());
        a->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        a->set_target_zone(target->getZone()->getName().toStdString());
        a->set_target_card_id(target->getId());
        GameEventStorage ges;
        return run(from, cmd, ges);
    }

    static Response::ResponseCode arrowPlayer(Server_Player *from, Server_Card *source, Server_Player *target)
    {
        GameCommand cmd;
        auto *a = cmd.MutableExtension(Command_CreateArrow::ext);
        a->set_start_player_id(from->getPlayerId());
        a->set_start_zone(ZoneNames::STACK);
        a->set_start_card_id(source->getId());
        a->set_target_player_id(target->getPlayerId());
        GameEventStorage ges;
        return run(from, cmd, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : 12345);
        return run(player, cmd, ges);
    }

    Response::ResponseCode
    answer(Server_Player *player, const QList<int> &options, GameEventStorage &ges, bool cancel = false)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            return Response::RespContextError;
        }
        GameCommand cmd;
        auto *resp = cmd.MutableExtension(Command_PromptResponse::ext);
        resp->set_prompt_id(pending->promptId);
        if (cancel) {
            resp->set_cancel(true);
        } else {
            for (int opt : options) {
                resp->add_option(opt);
            }
        }
        return run(player, cmd, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_UndoResolve::ext);
        return run(player, cmd, ges);
    }

    static Response::ResponseCode moveByHand(Server_Player *player, const char *from, const char *to, int cardIdOrPos)
    {
        GameCommand cmd;
        auto *mc = cmd.MutableExtension(Command_MoveCard::ext);
        mc->set_start_zone(from);
        mc->set_target_player_id(player->getPlayerId());
        mc->set_target_zone(to);
        mc->set_x(0);
        mc->set_y(0);
        mc->mutable_cards_to_move()->add_card()->set_card_id(cardIdOrPos);
        GameEventStorage ges;
        return run(player, cmd, ges);
    }

    static int optionIndex(const PendingResolve *pending, int cardId)
    {
        const QString key = QStringLiteral("c%1").arg(cardId);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options.at(i).key == key) {
                return i;
            }
        }
        return -1;
    }

    static Event_PromptRequest promptSentTo(const QuietUserInterface *ui, int promptId)
    {
        for (const GameEvent &event : ui->sent) {
            if (event.HasExtension(Event_PromptRequest::ext)) {
                const auto req = event.GetExtension(Event_PromptRequest::ext);
                if (req.prompt().prompt_id() == promptId) {
                    return req;
                }
            }
        }
        return {};
    }

    static QString noticeReason(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST_F(F17PauseMultiTest, DrawThenScrySeesPostDrawTopCardsAndUndoesAtomically)
{
    startGame();
    const QList<int> initialDeck = ids(players[0], ZoneNames::DECK);
    ASSERT_GE(initialDeck.size(), 4);
    const QString drawnName = zone(players[0], ZoneNames::DECK)->getCards().at(0)->getName();
    const QString top1Name = zone(players[0], ZoneNames::DECK)->getCards().at(1)->getName();
    const QString top2Name = zone(players[0], ZoneNames::DECK)->getCards().at(2)->getName();

    Server_Card *serum = put(players[0], "Test Serum", ZoneNames::STACK);
    const QList<int> beforeDeck = ids(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], serum, ges), Response::RespOk);
    const PendingResolve *p1 = game->getPendingResolve();
    ASSERT_NE(p1, nullptr);
    EXPECT_EQ(p1->responderId, players[0]->getPlayerId());
    // Draw happened BEFORE Scry asked: 1 card moved to hand, top 2 in prompt match post-draw library!
    EXPECT_EQ(names(players[0], ZoneNames::HAND), QStringList{drawnName});
    EXPECT_EQ(ids(players[0], ZoneNames::DECK), beforeDeck.mid(1));
    ASSERT_EQ(p1->spec.options.size(), 2);
    EXPECT_EQ(p1->spec.options[0].label, top1Name);
    EXPECT_EQ(p1->spec.options[1].label, top2Name);
    // Opponents do not see the scried card options!
    const Event_PromptRequest otherReq = promptSentTo(uis[1], p1->promptId);
    EXPECT_EQ(otherReq.prompt().options_size(), 0);

    // Put card 0 (post-draw top) on bottom, leave card 1 on top
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], {0}, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Serum"});
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first()->getName(), top2Name);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().last()->getName(), top1Name);

    // Single undoRestore puts back Scry + Draw + Serum
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().isEmpty());
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Serum"});
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().at(0)->getName(), drawnName);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().at(1)->getName(), top1Name);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().at(2)->getName(), top2Name);
}

TEST_F(F17PauseMultiTest, TwoRememberingDiscardsAfterADrawAreBothCounted)
{
    for (const int handSize : {2, 1}) {
        startGame();
        Server_Card *spell = put(players[0], "Test Twice Discard", ZoneNames::STACK);
        clearHand(players[0]);
        if (handSize == 1) {
            // Only one card left to draw, so the second discard finds an empty hand.
            Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
            while (deck->getCards().size() > 1) {
                GameEventStorage ges;
                CardToMove move;
                move.set_card_id(0);
                ASSERT_EQ(players[0]->moveCard(ges, deck, {&move}, zone(players[0], ZoneNames::EXILE), 0, 0),
                          Response::RespOk);
            }
        }
        const int life = players[0]->getLifeTotal();
        const int grave = zone(players[0], ZoneNames::GRAVE)->getCards().size();
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeReason(ges).toStdString();
        for (int i = 0; i < handSize && game->getPendingResolve(); ++i) {
            ASSERT_EQ(answer(players[0], {0}, ges), Response::RespOk);
        }
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().isEmpty());
        EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave + handSize + 1);
        EXPECT_EQ(players[0]->getLifeTotal(), handSize == 2 ? life + 3 : life);
        GameEventStorage undoGes;
        ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
        EXPECT_EQ(players[0]->getLifeTotal(), life);
        EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave);
        delete game;
        game = nullptr;
    }
}

TEST_F(F17PauseMultiTest, RememberedCardsBackInTheLibraryAreStillThoseCardsAfterAPause)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Mill Back", ZoneNames::STACK);
    put(players[0], "Test Forest", ZoneNames::HAND);
    put(players[0], "Test Leaf", ZoneNames::HAND);
    for (const char *name : {"Test Rock", "Test Walker"}) { // mana values 2 and 3, on top of the library
        Server_Card *top = put(players[0], name, ZoneNames::HAND);
        ASSERT_NE(top, nullptr);
        CardToMove move;
        move.set_card_id(top->getId());
        GameEventStorage moveGes;
        ASSERT_EQ(players[0]->moveCard(moveGes, zone(players[0], ZoneNames::HAND), {&move},
                                       zone(players[0], ZoneNames::DECK), 0, 0),
                  Response::RespOk);
    }
    ASSERT_EQ(names(players[0], ZoneNames::DECK).mid(0, 2), (QStringList{"Test Walker", "Test Rock"}));
    const int life = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeReason(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << noticeReason(ges).toStdString();
    ASSERT_EQ(answer(players[0], {0}, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), life + 5);
}

TEST_F(F17PauseMultiTest, ACardBackInTheLibraryIsFoundAgainAfterAPause)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Seek Again", ZoneNames::STACK);
    put(players[0], "Test Walker", ZoneNames::EXILE);
    clearHand(players[0]);
    ASSERT_EQ(names(players[0], ZoneNames::DECK).count("Test Walker"), 1) << "only one card can be sought";
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeReason(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr) << noticeReason(ges).toStdString();
    ASSERT_EQ(names(players[0], ZoneNames::DECK).count("Test Walker"), 1) << noticeReason(ges).toStdString();
    ASSERT_EQ(answer(players[0], {0}, ges), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::HAND).count("Test Walker"), 1);
}

TEST_F(F17PauseMultiTest, ARememberingDiscardAfterABounceReadsTheChosenCard)
{
    startGame();
    Server_Card *walker = put(players[0], "Test Walker", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bounce Discard", ZoneNames::STACK);
    clearHand(players[0]);
    put(players[0], "Test Forest", ZoneNames::HAND);
    ASSERT_EQ(arrow(players[0], spell, walker), Response::RespOk);
    const int life = players[0]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeReason(ges).toStdString();
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.options.size(), 2) << "the card that came back can be discarded";
    Server_Card *returned = named(players[0], ZoneNames::HAND, "Test Walker");
    ASSERT_NE(returned, nullptr);
    ASSERT_EQ(answer(players[0], {optionIndex(pending, returned->getId())}, ges), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::HAND), QStringList{"Test Forest"});
    EXPECT_EQ(players[0]->getLifeTotal(), life + 3) << "its mana value is 3";
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), QStringList{"Test Walker"});
    EXPECT_EQ(players[0]->getLifeTotal(), life);
}

TEST_F(F17PauseMultiTest, TakenByNightmaresExilingOnlyEnchantmentSkipsScryWithoutLeakingLibrary)
{
    startGame();
    Server_Card *enchBear = put(players[0], "Test Ench Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Nightmares", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, enchBear), Response::RespOk);
    const QList<int> beforeDeck = ids(players[0], ZoneNames::DECK);
    uis[0]->sent.clear();
    uis[1]->sent.clear();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Exiling our only enchantment made ConditionPresent$ Enchantment.YouCtrl false after exile: no Scry prompt!
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (const GameEvent &ev : uis[0]->sent) {
        EXPECT_FALSE(ev.HasExtension(Event_PromptRequest::ext));
    }
    EXPECT_EQ(ids(players[0], ZoneNames::DECK), beforeDeck);
    EXPECT_EQ(names(players[0], ZoneNames::EXILE), QStringList{"Test Ench Bear"});
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Nightmares"});

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), QStringList{"Test Ench Bear"});
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Nightmares"});
}

TEST_F(F17PauseMultiTest, TakenByNightmaresWithAnotherEnchantmentPromptsScryAndUndoes)
{
    startGame();
    put(players[0], "Test Enchantment", ZoneNames::TABLE);
    Server_Card *oppBear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Nightmares", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, oppBear), Response::RespOk);
    const QList<int> beforeDeck = ids(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Exile ran, now paused at Scry 2
    EXPECT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(names(players[1], ZoneNames::EXILE), QStringList{"Test Bear"});
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    ASSERT_EQ(p->spec.options.size(), 2);

    // Put both on bottom, wait: 2 on bottom needs only 1 answer (or order of bottom): put card 0 on bottom
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], {0}, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first()->getId(), beforeDeck[1]);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().last()->getId(), beforeDeck[0]);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(ids(players[0], ZoneNames::DECK), beforeDeck);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Bear"});
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Nightmares"});
}

TEST_F(F17PauseMultiTest, RecoilScryGateOnBouncedTargetHoldsPromptsAndUndoes)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Recoil", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const QList<int> beforeDeck = ids(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The gate reads the target (mana value 2) as the pause is planned, so the bounce ran and Scry is asked.
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Bear"});
    ASSERT_NE(game->getPendingResolve(), nullptr);

    GameEventStorage done;
    ASSERT_EQ(answer(players[0], {}, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(ids(players[0], ZoneNames::DECK), beforeDeck);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Bear"});
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Recoil"});
}

TEST_F(F17PauseMultiTest, RecoilScryGateOnBouncedTargetFailsSkipsPromptButBounces)
{
    startGame();
    Server_Card *walker = put(players[1], "Test Walker", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Recoil", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, walker), Response::RespOk);
    const QList<int> beforeDeck = ids(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Mana value 3 fails the gate: no Scry prompt, the bounce still happened.
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Walker"});
    EXPECT_EQ(ids(players[0], ZoneNames::DECK), beforeDeck);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Walker"});
}

TEST_F(F17PauseMultiTest, RecoilUntappedGateFailsOnTappedTargetEvenThoughItIsUntappedInHand)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setTapped(true);
    Server_Card *spell = put(players[0], "Test Recoil Untapped", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const QList<int> beforeDeck = ids(players[0], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The target was tapped when the spell resolved; it reads untapped once in hand, which must not let Scry run.
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Bear"});
    EXPECT_EQ(ids(players[0], ZoneNames::DECK), beforeDeck);
}

TEST_F(F17PauseMultiTest, FailedFordingConditionalSurveilAndUndo)
{
    startGame();
    put(players[0], "Test Desert", ZoneNames::TABLE);
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Fording", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, rock), Response::RespOk);
    const int topId = zone(players[0], ZoneNames::DECK)->getCards().first()->getId();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Rock"});
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    ASSERT_EQ(p->spec.options.size(), 1);
    EXPECT_EQ(promptSentTo(uis[1], p->promptId).prompt().options_size(), 0);

    // Put top card into graveyard via Surveil 1
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], {0}, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 2); // surveilled card + Test Fording
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().at(0)->getId() == topId ||
                  zone(players[0], ZoneNames::GRAVE)->getCards().at(1)->getId() == topId,
              true);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Rock"});
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first()->getId(), topId);
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Fording"});
}

TEST_F(F17PauseMultiTest, SmallpoxMultiPlayerPausesAcrossStagesAndUndoesAtomically)
{
    startGame();
    // P0: Dryad (Creature Land) + Forest (Land), 2 cards in hand
    // P1: Bear + Ench Bear (2 creatures), Forest, 2 cards in hand
    // P2: Bear (1 creature), Forest (1 land), 1 card in hand
    Server_Card *p0Leaf = put(players[0], "Test Leaf", ZoneNames::HAND);
    Server_Card *p0Rock = put(players[0], "Test Rock", ZoneNames::HAND);
    put(players[0], "Test Dryad", ZoneNames::TABLE);
    put(players[0], "Test Forest", ZoneNames::TABLE);

    Server_Card *p1Leaf = put(players[1], "Test Leaf", ZoneNames::HAND);
    Server_Card *p1Rock = put(players[1], "Test Rock", ZoneNames::HAND);
    Server_Card *p1Bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *p1EnchBear = put(players[1], "Test Ench Bear", ZoneNames::TABLE);
    put(players[1], "Test Forest", ZoneNames::TABLE);

    put(players[2], "Test Leaf", ZoneNames::HAND);
    put(players[2], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Forest", ZoneNames::TABLE);

    Server_Card *spell = put(players[0], "Test Smallpox", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);

    // LoseLife 1 already executed! Now paused at Discard for P0 (P2 has 1 card -> won't be asked).
    EXPECT_EQ(players[0]->getLifeTotal(), 39);
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
    EXPECT_EQ(players[2]->getLifeTotal(), 39);
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->responderId, players[0]->getPlayerId());

    // P0 discards Leaf
    GameEventStorage g1;
    ASSERT_EQ(answer(players[0], {optionIndex(p, p0Leaf->getId())}, g1), Response::RespOk);
    p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->responderId, players[1]->getPlayerId());
    (void)p0Rock;

    // P1 discards Rock -> executes Discard for P0, P1, P2! Now P0 has 1 creature (Dryad), P2 has 1 creature -> asks P1!
    GameEventStorage g2;
    ASSERT_EQ(answer(players[1], {optionIndex(p, p1Rock->getId())}, g2), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Leaf"});
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Rock"});
    EXPECT_EQ(names(players[2], ZoneNames::GRAVE), QStringList{"Test Leaf"});
    p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->responderId, players[1]->getPlayerId());
    (void)p1Leaf;
    (void)p1EnchBear;

    // P1 sacrifices Bear -> executes Sac Creature (Dryad gone for P0, Bear gone for P1, Bear gone for P2)!
    // Then Sac Land: P0 only has Forest left (Dryad died in Sac Creature!), P1 has 1 Forest, P2 has 1 Forest ->
    // auto-finishes!
    GameEventStorage g3;
    ASSERT_EQ(answer(players[1], {optionIndex(p, p1Bear->getId())}, g3), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), QStringList{});
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Ench Bear"});
    EXPECT_EQ(names(players[2], ZoneNames::TABLE), QStringList{});
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().size() == 4); // Leaf, Dryad, Forest, Smallpox

    // Single undoRestore puts EVERYTHING back for all 3 players!
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 2);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 2);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 3);
    EXPECT_EQ(zone(players[2], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Smallpox"});
}

TEST_F(F17PauseMultiTest, UndoWhilePausedMidMultiPickTakesBackExecutedSegments)
{
    startGame();
    put(players[0], "Test Leaf", ZoneNames::HAND);
    put(players[0], "Test Rock", ZoneNames::HAND);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *p1Bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Ench Bear", ZoneNames::TABLE);

    Server_Card *spell = put(players[0], "Test Smallpox", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    // Answer Discard for P0 -> progresses to Sac Creature prompt for P1
    GameEventStorage g1;
    ASSERT_EQ(answer(players[0], {0}, g1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    (void)p1Bear;

    // Undo right now while P1's Sac prompt is open!
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Smallpox"});
}

TEST_F(F17PauseMultiTest, ManualMoveDuringSecondPickMakesAnswerStale)
{
    startGame();
    Server_Card *leaf = put(players[1], "Test Leaf", ZoneNames::HAND);
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::HAND);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Trailing Life", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    const int rockOpt = optionIndex(p, rock->getId());
    ASSERT_GE(rockOpt, 0);
    (void)leaf;

    // P1 moves Rock out of hand by hand!
    ASSERT_EQ(moveByHand(players[1], ZoneNames::HAND, ZoneNames::EXILE, rock->getId()), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);

    GameEventStorage late;
    EXPECT_NE(answer(players[1], {rockOpt}, late), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    // Bear stayed bounced, Rock stayed exiled, spell stayed on stack, GainLife 3 did NOT happen
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Trailing Life"});
}

TEST_F(F17PauseMultiTest, DeathCloudWithXPaidExecutesAndUndoesAtomically)
{
    startGame();
    put(players[0], "Test Leaf", ZoneNames::HAND);
    put(players[0], "Test Rock", ZoneNames::HAND);
    put(players[0], "Test Bear", ZoneNames::HAND);
    put(players[1], "Test Leaf", ZoneNames::HAND);
    put(players[1], "Test Rock", ZoneNames::HAND);
    put(players[1], "Test Forest", ZoneNames::TABLE);

    Server_Card *cloud = put(players[0], "Test Death Cloud", ZoneNames::STACK);
    cloud->setXPaid(2);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], cloud, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->responderId, players[0]->getPlayerId());

    GameEventStorage g1;
    ASSERT_EQ(answer(players[0], {0, 1}, g1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr); // P1 had 2 cards -> auto-discarded; 1 Forest -> auto-sac'd
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 3);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 2);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Death Cloud"});
}

TEST_F(F17PauseMultiTest, BlightningAndTrailingLifeChainsExecuteAndUndoCleanly)
{
    startGame();
    // 1. Blightning targeting player -> deals 3 damage, pauses for Discard 2; the trailing Discard on
    // TargetedController also names the targeted player, so it takes the last card without asking again
    put(players[1], "Test Leaf", ZoneNames::HAND);
    put(players[1], "Test Rock", ZoneNames::HAND);
    put(players[1], "Test Bear", ZoneNames::HAND);
    Server_Card *blight = put(players[0], "Test Blightning", ZoneNames::STACK);
    ASSERT_EQ(arrowPlayer(players[0], blight, players[1]), Response::RespOk);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], blight, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->responderId, players[1]->getPlayerId());

    GameEventStorage done;
    ASSERT_EQ(answer(players[1], {0, 1}, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 0)
        << "the trailing TargetedController discard runs too";

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 3);
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Blightning"});

    // 2. Blightning targeting planeswalker -> deals 3 loyalty damage, skips TargetedPlayer, asks TargetedController
    Server_Card *walker = put(players[1], "Test Walker", ZoneNames::TABLE);
    const int loyaltyId = walker->counterIdForType(QStringLiteral("loyalty"));
    ASSERT_GE(loyaltyId, 0);
    ASSERT_TRUE(walker->setCounterWithType(loyaltyId, QStringLiteral("loyalty"), 4));
    ASSERT_EQ(walker->getCounter(loyaltyId), 4);
    Server_Card *blight2 = put(players[0], "Test Blightning", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], blight2, walker), Response::RespOk);
    GameEventStorage gesPw;
    ASSERT_EQ(resolve(players[0], blight2, gesPw), Response::RespOk);
    EXPECT_EQ(walker->getCounter(loyaltyId), 1);
    p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->responderId, players[1]->getPlayerId());
    GameEventStorage donePw;
    ASSERT_EQ(answer(players[1], {0, 1}, donePw), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 1);
    GameEventStorage undoPw;
    ASSERT_EQ(undoResolve(players[0], undoPw), Response::RespOk);
    EXPECT_EQ(walker->getCounter(loyaltyId), 4);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 3);

    // 3. Trailing GainLife after paused Discard (Test Trailing Life)
    clearTable(players[1]);
    Server_Card *p1Dryad = put(players[1], "Test Dryad", ZoneNames::TABLE);
    Server_Card *trail = put(players[0], "Test Trailing Life", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], trail, p1Dryad), Response::RespOk);
    GameEventStorage gesT;
    ASSERT_EQ(resolve(players[0], trail, gesT), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "GainLife has not run yet";
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage doneT;
    ASSERT_EQ(answer(players[1], {0}, doneT), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 43);
    GameEventStorage undoT;
    ASSERT_EQ(undoResolve(players[0], undoT), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Dryad"});
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 3);

    // 4. Draw -> Discard -> GainLife
    Server_Card *ddg = put(players[0], "Test Draw Dis Gain", ZoneNames::STACK);
    GameEventStorage gesD;
    ASSERT_EQ(resolve(players[0], ddg, gesD), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage doneD;
    ASSERT_EQ(answer(players[0], {0}, doneD), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 43);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);
    GameEventStorage undoD;
    ASSERT_EQ(undoResolve(players[0], undoD), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 0);
}

TEST_F(F17PauseMultiTest, TriggersWaitAcrossMultiStagePauseUntilFinalResolution)
{
    startGame();
    put(players[0], "Test Witness", ZoneNames::TABLE);
    put(players[0], "Test Watcher", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Token Sac Scry", ZoneNames::STACK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Token made; Sacrifice waiting; Witness ETB trigger MUST NOT be on stack yet!
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1); // only spell
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);

    // Sac Bear -> moves to Scry 1 pause; triggers STILL wait until Scry finishes!
    GameEventStorage g1;
    ASSERT_EQ(answer(players[0], {0}, g1), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1); // only spell
    ASSERT_NE(game->getPendingResolve(), nullptr);

    // Answer Scry 1 -> now spell leaves AND Witness + Watcher triggers go on stack!
    GameEventStorage g2;
    ASSERT_EQ(answer(players[0], {}, g2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 2); // Witness + Watcher offers
}

TEST_F(F17PauseMultiTest, AutomationOffRefusesResolve)
{
    startGame(false, false);
    Server_Card *serum = put(players[0], "Test Serum", ZoneNames::STACK);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], serum, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Serum"});
}

TEST_F(F17PauseMultiTest, PausedForeignOwnerSpellMovesToOwnersGraveyardAndUndoesAtomically)
{
    startGame();
    const QList<int> initialDeck = ids(players[0], ZoneNames::DECK);
    ASSERT_GE(initialDeck.size(), 4);
    const QString drawnName = zone(players[0], ZoneNames::DECK)->getCards().at(0)->getName();
    const QString top1Name = zone(players[0], ZoneNames::DECK)->getCards().at(1)->getName();

    Server_Card *serum = put(players[0], "Test Serum", ZoneNames::STACK);
    serum->setAnnotation(QStringLiteral("Owner: B"));

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], serum, ges), Response::RespOk);
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(names(players[0], ZoneNames::HAND), QStringList{drawnName});

    GameEventStorage done;
    ASSERT_EQ(answer(players[0], {0}, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Serum"});

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().isEmpty());
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Serum"});
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().first()->getAnnotation(), QStringLiteral("Owner: B"));
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().at(0)->getName(), drawnName);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().at(1)->getName(), top1Name);
}

TEST_F(F17PauseMultiTest, VanishedTargetAcrossPauseIsDroppedCleanlyPerCr6082b)
{
    startGame();
    // 1. Single post-pause target vanishes while paused -> dropped cleanly instead of failing STALE
    Server_Card *bear1 = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell1 = put(players[0], "Test Scry Dmg", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell1, bear1), Response::RespOk);

    GameEventStorage ges1;
    ASSERT_EQ(resolve(players[0], spell1, ges1), Response::RespOk);
    const PendingResolve *p1 = game->getPendingResolve();
    ASSERT_NE(p1, nullptr);
    ASSERT_NE(p1->paused, nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 1);

    ASSERT_EQ(moveByHand(players[1], ZoneNames::TABLE, ZoneNames::GRAVE, bear1->getId()), Response::RespOk);

    GameEventStorage done1;
    ASSERT_EQ(answer(players[0], {}, done1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Scry Dmg"});
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Bear"});

    // 2. Two targets on post-pause link, one vanishes during pause -> survivor still takes damage
    Server_Card *bearA = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bearB = put(players[1], "Test Ench Bear", ZoneNames::TABLE);
    Server_Card *spell2 = put(players[0], "Test Scry Dmg", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell2, bearA), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell2, bearB), Response::RespOk);

    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell2, ges2), Response::RespOk);
    const PendingResolve *p2 = game->getPendingResolve();
    ASSERT_NE(p2, nullptr);
    ASSERT_NE(p2->paused, nullptr);

    ASSERT_EQ(moveByHand(players[1], ZoneNames::TABLE, ZoneNames::EXILE, bearA->getId()), Response::RespOk);

    GameEventStorage done2;
    ASSERT_EQ(answer(players[0], {}, done2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{});
    EXPECT_EQ(names(players[1], ZoneNames::EXILE), QStringList{"Test Bear"});
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), (QStringList{"Test Ench Bear", "Test Bear"}));

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), QStringList{"Test Ench Bear"});
    EXPECT_EQ(bearB->getDamage(), 0);
}

TEST_F(F17PauseMultiTest, PrePauseZoneHandlerRememberChangedResolvesAtDestinationAndUndoes)
{
    startGame();
    // 1. Graveyard -> Exile (RememberChanged) -> Scry -> Exile -> Battlefield
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Rem Grave", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_EQ(names(players[0], ZoneNames::EXILE), QStringList{"Test Bear"});

    GameEventStorage done;
    ASSERT_EQ(answer(players[0], {}, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), QStringList{"Test Bear"});
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Rem Grave"});

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Bear"});
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Rem Grave"});

    // 2. Opponent's Graveyard -> Your Battlefield (GainControl$ True, new cardId) -> Scry -> Pump Remembered
    EXPECT_EQ(moveByHand(players[0], ZoneNames::STACK, ZoneNames::EXILE, spell->getId()), Response::RespOk);
    Server_Card *oppBear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *steal = put(players[0], "Test Rem Steal", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], steal, oppBear), Response::RespOk);

    GameEventStorage gesSteal;
    ASSERT_EQ(resolve(players[0], steal, gesSteal), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), QStringList{"Test Bear"});

    GameEventStorage doneSteal;
    ASSERT_EQ(answer(players[0], {}, doneSteal), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().first()->getPT(), QStringLiteral("4/4"));

    GameEventStorage undoSteal;
    ASSERT_EQ(undoResolve(players[0], undoSteal), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Bear"});
    EXPECT_EQ(names(players[0], ZoneNames::STACK), QStringList{"Test Rem Steal"});
}

TEST_F(F17PauseMultiTest, DestroySacrificeAfterAnEarlierStepPausesAndDestroysThePick)
{
    startGame();
    Server_Card *forest = put(players[0], "Test Forest", ZoneNames::TABLE);
    put(players[0], "Test Desert", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Destroy Sac", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    GameEventStorage g1;
    ASSERT_EQ(answer(players[0], {optionIndex(p, forest->getId())}, g1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[0], ZoneNames::TABLE), QStringList{"Test Desert"});
    EXPECT_TRUE(names(players[0], ZoneNames::GRAVE).contains("Test Forest"));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
}

// #2646: the pick's prompt names what will happen to the card, which matters for an indestructible one.
TEST_F(F17PauseMultiTest, DestroyPickPromptSaysDestroy)
{
    startGame();
    put(players[0], "Test Forest", ZoneNames::TABLE);
    put(players[0], "Test Desert", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Destroy Sac", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->spec.text, QStringLiteral("Destroy 1 permanent(s)"));
    EXPECT_EQ(promptSentTo(uis[0], p->promptId).prompt().text(), "Destroy 1 permanent(s)");
}

TEST_F(F17PauseMultiTest, SacrificePickPromptSaysSacrifice)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Dryad", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Parent Sac", ZoneNames::STACK);
    ASSERT_EQ(arrowPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->spec.text, QStringLiteral("Sacrifice 1 permanent(s)"));
    EXPECT_EQ(promptSentTo(uis[1], p->promptId).prompt().text(), "Sacrifice 1 permanent(s)");
}

TEST_F(F17PauseMultiTest, AnIndestructibleCreaturePickedForADestroySacrificeStays)
{
    startGame();
    Server_Card *guard = put(players[1], "Test Stoneguard", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Destroy Edict", ZoneNames::STACK);
    ASSERT_EQ(arrowPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeReason(ges).toStdString();
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->responderId, players[1]->getPlayerId());
    ASSERT_GE(optionIndex(p, guard->getId()), 0) << "an indestructible creature is a legal choice";
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], {optionIndex(p, guard->getId())}, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[1], ZoneNames::TABLE), (QStringList{"Test Stoneguard", "Test Bear"}));
    EXPECT_TRUE(names(players[1], ZoneNames::GRAVE).isEmpty());
}

TEST_F(F17PauseMultiTest, ACreatureDestroyedByADestroySacrificeOffersItsDiesTrigger)
{
    startGame();
    Server_Card *mourner = put(players[1], "Test Mourner", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Destroy Edict", ZoneNames::STACK);
    ASSERT_EQ(arrowPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << noticeReason(ges).toStdString();
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], {optionIndex(p, mourner->getId())}, done), Response::RespOk);
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Mourner"});
    EXPECT_EQ(names(players[1], ZoneNames::STACK).size(), 1) << "the dies trigger is offered";
}

TEST_F(F17PauseMultiTest, ParentTargetDiscardAfterAnEarlierDiscardPausesAndAsksTheCaster)
{
    startGame();
    Server_Card *myLeaf = put(players[0], "Test Leaf", ZoneNames::HAND);
    put(players[0], "Test Rock", ZoneNames::HAND);
    put(players[1], "Test Leaf", ZoneNames::HAND);
    Server_Card *theirRock = put(players[1], "Test Rock", ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Parent Discard", ZoneNames::STACK);
    ASSERT_EQ(arrowPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->responderId, players[1]->getPlayerId()); // the target picks what the caster discards
    GameEventStorage g1;
    ASSERT_EQ(answer(players[1], {optionIndex(p, myLeaf->getId())}, g1), Response::RespOk);
    EXPECT_EQ(names(players[0], ZoneNames::GRAVE), QStringList{"Test Leaf"});
    p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->responderId, players[0]->getPlayerId()); // the caster picks what the target discards
    GameEventStorage g2;
    ASSERT_EQ(answer(players[0], {optionIndex(p, theirRock->getId())}, g2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Rock"});
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Leaf"});
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), 2);
}

TEST_F(F17PauseMultiTest, ParentTargetSacrificeAfterAnEarlierStepPausesAndAsksTheTarget)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Parent Sac", ZoneNames::STACK);
    ASSERT_EQ(arrowPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(p->responderId, players[1]->getPlayerId());
    GameEventStorage g1;
    ASSERT_EQ(answer(players[1], {optionIndex(p, bear->getId())}, g1), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Bear"});
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2);
}

TEST_F(F17PauseMultiTest, ClashOtherwiseBranchDiscardPausesAndAsksTheTargetForOnlyOneCard)
{
    startGame();
    put(players[1], "Test Leaf", ZoneNames::HAND);
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::HAND);
    // Top of each library: the caster's Leaf (mana value 1) loses to the opponent's Rock (2), so Otherwise runs.
    Server_Card *casterTop = put(players[0], "Test Leaf", ZoneNames::HAND);
    Server_Card *theirTop = put(players[1], "Test Rock", ZoneNames::HAND);
    ASSERT_EQ(moveByHand(players[0], ZoneNames::HAND, ZoneNames::DECK, casterTop->getId()), Response::RespOk);
    ASSERT_EQ(moveByHand(players[1], ZoneNames::HAND, ZoneNames::DECK, theirTop->getId()), Response::RespOk);
    Server_Card *spell = put(players[0], "Test Clash Discard", ZoneNames::STACK);
    ASSERT_EQ(arrowPlayer(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    // The Clash asks who to clash with, then each clasher where their revealed card goes; keep both on top.
    for (int guard = 0; guard < 4 && game->getPendingResolve() &&
                        (game->getPendingResolve()->spec.kind == PromptSpec::PickPlayer ||
                         game->getPendingResolve()->spec.kind == PromptSpec::PickMode);
         ++guard) {
        Server_Player *responder = players[game->getPendingResolve()->responderId];
        GameEventStorage c;
        ASSERT_EQ(answer(responder, {0}, c), Response::RespOk);
    }
    const PendingResolve *p = game->getPendingResolve();
    ASSERT_NE(p, nullptr) << "the Otherwise discard pauses for the targeted player's pick";
    EXPECT_EQ(p->responderId, players[1]->getPlayerId());
    GameEventStorage g;
    ASSERT_EQ(answer(players[1], {optionIndex(p, rock->getId())}, g), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "only the Otherwise branch's one discard is asked";
    EXPECT_EQ(names(players[1], ZoneNames::GRAVE), QStringList{"Test Rock"});
    EXPECT_EQ(names(players[1], ZoneNames::HAND), QStringList{"Test Leaf"});
}

} // namespace
