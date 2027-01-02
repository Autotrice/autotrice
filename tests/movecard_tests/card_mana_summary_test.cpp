/** @file card_mana_summary_test.cpp
 *  @brief The per-card mana summary (ServerInfo_Card.mana, Event_CardEffectsChanged) says what the server's
 *         mana rules would offer, follows the board, and matches what a rejoining client gets. Made-up cards, and real
 * Forge scripts (skipped without FORGE_CARDSFOLDER).
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_turn_service.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QMap>
#include <QPair>
#include <QProcessEnvironment>
#include <QSet>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_card_effects_changed.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

/// Follows the mana summaries of Event_CardEffectsChanged as a client does.
class FollowingUserInterface : public Server_AbstractUserInterface
{
public:
    FollowingUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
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
            if (!event.HasExtension(Event_CardEffectsChanged::ext)) {
                continue;
            }
            for (const auto &card : event.GetExtension(Event_CardEffectsChanged::ext).cards()) {
                const QPair<int, int> key{card.player_id(), card.card_id()};
                ++entries[key];
                if (card.has_mana()) {
                    shown[key] = card.mana();
                } else {
                    shown.remove(key);
                }
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QMap<QPair<int, int>, int> entries;
    QMap<QPair<int, int>, ServerInfo_CardMana> shown;
};

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"grove", "Name:Test Grove\nTypes:Basic Land Forest\n"},
    {"plains", "Name:Test Steppe\nTypes:Basic Land Plains\n"},
    {"tower", "Name:Test Tower\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo U W\n"},
    {"ring", "Name:Test Ring\nManaCost:1\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ C | Amount$ 2\n"},
    {"signet", "Name:Test Signet\nManaCost:2\nTypes:Artifact\nA:AB$ Mana | Cost$ 1 T | Produced$ W U\n"},
    {"pain", "Name:Test Pain\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ Combo W U | SubAbility$ DBPain\n"
             "A:AB$ Mana | Cost$ T | Produced$ C\nSVar:DBPain:DB$ DealDamage | Defined$ You | NumDmg$ 1\n"},
    {"hoard", "Name:Test Hoard\nTypes:Artifact Treasure\nA:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ Any\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"untapper", "Name:Test Untapper\nManaCost:2\nTypes:Artifact Creature Scarecrow\nPT:1/1\nA:AB$ Mana | Cost$ 2 Q | "
                 "Produced$ Any\n"},
    {"uncolor", "Name:Test Uncolor\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Produced$ ChosenColor\nA:AB$ Mana | Cost$ T "
                "| Produced$ C\n"},
    {"ruin", "Name:Test Ruin\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ U | IsPresent$ Plains.YouCtrl\n"},
    {"vessel", "Name:Test Vessel\nTypes:Artifact\nA:AB$ Mana | Cost$ T | Amount$ 2 | Produced$ Combo AnyDifferent\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"grant", "Name:Test Grant\nManaCost:2 G\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ Tap | Description$ x\n"
              "SVar:Tap:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"drawland", "Name:Test Drawland\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ C\n"
                 "A:AB$ Mana | Cost$ T | Produced$ U | SubAbility$ DBDraw\n"
                 "SVar:DBDraw:DB$ Sacrifice | SacValid$ Self\n"},
    {"once", "Name:Test Once\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G | ActivationLimit$ 1\n"},
    {"combat", "Name:Test Combat\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G | ActivationPhases$ BeginCombat\n"},
    {"nugget", "Name:Test Nugget\nTypes:Artifact Treasure\nA:AB$ Mana | Cost$ T Sac<1/CARDNAME> | Produced$ R\n"},
    {"vault", "Name:Test Vault\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ R | IsPresent$ Treasure.YouCtrl\n"},
    {"spy", "Name:Test Spy\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ R | IsPresent$ Plains.OppCtrl\n"},
    {"mute", "Name:Test Mute\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Artifact | RemoveAllAbilities$ True | Description$ x\n"},
    {"twin", "Name:Test Twin\nTypes:Land\nA:AB$ Mana | Cost$ T | Produced$ G | IsPresent$ Plains.YouCtrl\n"
             "A:AB$ Mana | Cost$ T | Produced$ G | IsPresent$ Forest.YouCtrl\n"},
    {"front", "Name:Test Front\nTypes:Land\nAlternateMode:DoubleFaced\n\nALTERNATE\n\n"
              "Name:Test Back\nTypes:Land Plains\n"},
    // costs that move cards nobody else can see, and replacements that read those cards
    {"miller", "Name:Test Miller\nTypes:Artifact\nA:AB$ Mana | Cost$ T Mill<1> | Produced$ C\n"},
    {"gem", "Name:Test Gem\nTypes:Artifact\n"
            "A:AB$ Mana | Cost$ Sac<1/CARDNAME> Discard<0/Hand> | Produced$ Any | Amount$ 3\n"},
    {"altar", "Name:Test Altar\nTypes:Artifact\nA:AB$ Mana | Cost$ T Discard<1/Creature> | Produced$ B\n"},
    {"bloom", "Name:Test Bloom\nTypes:Artifact\nA:AB$ Mana | Cost$ T ExileFromHand<1/Creature> | Produced$ G\n"},
    {"tomb", "Name:Test Tomb\nTypes:Artifact\nA:AB$ Mana | Cost$ T ExileFromGrave<1/Creature> | Produced$ B\n"},
    {"warden", "Name:Test Warden\nTypes:Enchantment\n"
               "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | "
               "ValidCard$ Card.Creature+!token+OppOwn | ReplaceWith$ Exile | Description$ x\n"
               "SVar:Exile:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | "
               "Defined$ ReplacedCard\n"},
    {"militant", "Name:Test Militant\nTypes:Enchantment\n"
                 "R:Event$ Moved | ActiveZones$ Battlefield | Destination$ Graveyard | ValidCard$ Instant,Sorcery | "
                 "ReplaceWith$ Exile | Description$ x\n"
                 "SVar:Exile:DB$ ChangeZone | Hidden$ True | Origin$ All | Destination$ Exile | "
                 "Defined$ ReplacedCard\n"},
    {"lizard", "Name:Test Lizard\nManaCost:G\nTypes:Creature Lizard\nPT:1/1\nK:Madness:0\n"},
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
};

/// Real scripts, read from FORGE_CARDSFOLDER.
const char *kForgeScripts[] = {"f/forest.txt",
                               "v/vivid_creek.txt",
                               "p/pentad_prism.txt",
                               "g/gaeas_cradle.txt",
                               "e/exotic_orchard.txt",
                               "f/food_chain.txt",
                               "m/mana_reflection.txt",
                               "c/contamination.txt",
                               "w/wild_growth.txt",
                               "n/null_rod.txt",
                               "f/fertile_ground.txt",
                               "d/deranged_assistant.txt",
                               "a/anafenza_the_foremost.txt"};

QString forgeFolder()
{
    return QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
}

const char *kDeck[] = {"Test Grove",
                       "Test Grove",
                       "Test Steppe",
                       "Test Tower",
                       "Test Ring",
                       "Test Signet",
                       "Test Pain",
                       "Test Hoard",
                       "Test Elf",
                       "Test Ruin",
                       "Test Bear",
                       "Test Grant",
                       "Test Drawland",
                       "Test Once",
                       "Test Combat",
                       "Test Blank",
                       "Forest",
                       "Vivid Creek",
                       "Pentad Prism",
                       "Gaea's Cradle",
                       "Food Chain",
                       "Null Rod",
                       "Wild Growth",
                       "Contamination",
                       "Mana Reflection",
                       "Exotic Orchard",
                       "Test Bear",
                       "Test Nugget",
                       "Test Vault",
                       "Test Spy",
                       "Test Mute",
                       "Test Twin",
                       "Test Front",
                       "Fertile Ground",
                       "Test Vessel",
                       "Test Miller",
                       "Test Gem",
                       "Test Altar",
                       "Test Bloom",
                       "Test Tomb",
                       "Test Warden",
                       "Test Militant",
                       "Test Lizard",
                       "Test Zap",
                       "Deranged Assistant",
                       "Anafenza, the Foremost",
                       "Test Untapper",
                       "Test Uncolor"};

class CardManaSummaryTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    FollowingUserInterface *uis[3] = {}; ///< the permanents' controller, an opponent, a spectator
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    bool automate = true;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const char *path : kForgeScripts) {
            QFile file(forgeFolder() + "/" + path);
            if (!forgeFolder().isEmpty() && file.open(QIODevice::ReadOnly)) {
                server.library.addScript(path, QString::fromUtf8(file.readAll()));
            }
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new FollowingUserInterface(&server, users[i]);
        }
        startGame();
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = true,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        game->addPlayer(uis[0], rc, GameRoleInfo{}, false);
        game->addPlayer(uis[1], rc, GameRoleInfo{}, false);
        game->addPlayer(uis[2], rc, GameRoleInfo{.isJudge = false, .isSpectator = true}, false);
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            DeckList deck;
            for (const char *name : kDeck) {
                deck.addCard(name, "main");
            }
            for (int n = 0; n < 20; ++n) {
                deck.addCard("Test Grove", "main");
            }
            Command_DeckSelect cmd;
            cmd.set_deck(deck.writeToString_Native().toStdString());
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

    /// Runs a client's command and delivers its events to every client.
    void send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    void moveByCommand(Server_Player *player, Server_Card *card, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        send(player, command);
    }

    void giveControl(Server_Player *from, Server_Card *card, Server_Player *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        send(from, command);
        ASSERT_EQ(card->getZone(), zone(to, ZoneNames::TABLE));
    }

    /// Moves the first card called @p name of the hand or library straight to @p x in @p to, as no command does.
    void slip(Server_Player *player, const QString &name, const char *to, int x)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    ASSERT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), x, 0),
                              Response::RespOk);
                    ges.sendToGame(game);
                    return;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
    }

    /// Makes @p name the top card of the library.
    void stackTop(const QString &name)
    {
        slip(players[0], name, ZoneNames::DECK, 0);
        ASSERT_EQ(zone(players[0], ZoneNames::DECK)->getCards().first()->getName(), name);
        recompute();
    }

    /// Makes @p names the whole hand.
    void setHand(const QStringList &names)
    {
        Server_CardZone *hand = zone(players[0], ZoneNames::HAND);
        while (!hand->getCards().isEmpty()) {
            CardToMove move;
            move.set_card_id(hand->getCards().first()->getId());
            GameEventStorage ges;
            Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
            ASSERT_EQ(players[0]->moveCard(ges, hand, {&move}, deck, int(deck->getCards().size()), 0),
                      Response::RespOk);
            ges.sendToGame(game);
        }
        for (const QString &name : names) {
            slip(players[0], name, ZoneNames::HAND, 0);
        }
        ASSERT_EQ(hand->getCards().size(), names.size());
        recompute();
    }

    /// The tap itself still judges the real cards: it is left to the player, and nothing moves.
    void expectTheTapRefuses(Server_Card *card)
    {
        const ManaTapResult tap = ManaTapper(game, players[0], server.library).check(card, 0, {});
        EXPECT_EQ(tap.status, ManaTapResult::Refused) << card->getName().toStdString();
        EXPECT_TRUE(tap.unsupported) << card->getName().toStdString();
        const auto deckSize = zone(players[0], ZoneNames::DECK)->getCards().size();
        const auto handSize = zone(players[0], ZoneNames::HAND)->getCards().size();
        GameCommand command;
        command.MutableExtension(Command_TapForMana::ext)->set_card_id(card->getId());
        GameEventStorage ges;
        players[0]->processGameCommand(command, rc, ges);
        EXPECT_FALSE(card->getTapped());
        EXPECT_EQ(card->getZone(), zone(players[0], ZoneNames::TABLE));
        EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckSize);
        EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handSize);
    }

    /// What the summary of @p card says now, asked of the rules rather than read from an event.
    QString saysNow(Server_Card *card)
    {
        const auto summary =
            ManaTapper(game, static_cast<Server_Player *>(card->getZone()->getPlayer()), server.library).summary(card);
        if (!summary) {
            return QStringLiteral("nothing");
        }
        ServerInfo_CardMana mana;
        summary->fillProto(&mana);
        QStringList out;
        for (const auto &a : mana.abilities()) {
            out << QString::fromStdString(a.produces() + " " + ServerInfo_CardMana::Refusal_Name(a.refusal()));
        }
        return out.join(", ");
    }

    /// Takes the card called @p name from the hand or library to @p to; the last step is a client's move.
    Server_Card *put(Server_Player *player, const char *name, const char *to)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        Server_Card *found = nullptr;
        for (Server_Card *card : hand->getCards()) {
            found = card->getName() == QLatin1String(name) ? card : found;
        }
        const QList<Server_Card *> library = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < library.size() && !found; ++i) {
            if (library[i]->getName() == QLatin1String(name)) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, hand, 0, 0), Response::RespOk);
                found = library[i];
            }
        }
        if (!found) {
            ADD_FAILURE() << "no " << name;
            return nullptr;
        }
        moveByCommand(player, found, to);
        EXPECT_EQ(found->getZone(), zone(player, to));
        return found;
    }

    void turnFace(Server_Card *card, bool down)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_FlipCard::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_face_down(down);
        send(players[0], command);
    }

    void tapAttr(Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        send(players[0], command);
    }

    void nextTurn()
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        send(players[game->turn().getActivePlayer()], command);
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
        ges.sendToGame(game);
    }

    void setCounters(Server_Card *card, const char *type, int count)
    {
        card->setCounter(card->counterIdForType(QLatin1String(type)), count);
        recompute();
    }

    void tapForMana(Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_TapForMana::ext)->set_card_id(card->getId());
        send(players[0], command);
    }

    static QString sorted(QString mana)
    {
        std::sort(mana.begin(), mana.end());
        return mana;
    }

    /// No second rule, both ways: a usable entry is one the tap takes, with the same colours and amount, a
    /// refused one is one it refuses, and every ability the tap takes is shown as usable. @p bonus: the mana a
    /// TapsForMana bonus adds that the entry leaves out; where the bonus asks for its colour, this answers it.
    void expectSameAsTheTap(Server_Card *card, const QString &bonus = QString())
    {
        ASSERT_FALSE(card->getTapped());
        const std::string name = card->getName().toStdString();
        const ManaTapper tapper(game, players[0], server.library);
        const ServerInfo_CardMana mana = shownMana(card);
        QSet<int> usable;
        for (const auto &a : mana.abilities()) {
            const QString key = QString::fromStdString(a.ability_key());
            const QString produces = QString::fromStdString(a.produces());
            const ManaTapResult unpicked = tapper.check(card, a.ability_index(), {}, key);
            if (a.refusal() != ServerInfo_CardMana::NONE) {
                EXPECT_EQ(unpicked.status, ManaTapResult::Refused) << name << ": " << a.ShortDebugString();
                continue;
            }
            usable.insert(a.ability_index());
            EXPECT_NE(unpicked.status, ManaTapResult::Refused)
                << name << ": " << a.ShortDebugString() << " " << unpicked.reason.toStdString();
            if (a.amount() == 0 && a.dynamic() && unpicked.status == ManaTapResult::NeedsChoice) {
                continue; // what is picked decides the amount
            }
            if (a.choose() && unpicked.status == ManaTapResult::NeedsChoice && bonus.isEmpty()) {
                EXPECT_EQ(sorted(unpicked.options.join(QString())), sorted(produces)) << name;
            }
            if (a.different_colors()) {
                ASSERT_EQ(unpicked.status, ManaTapResult::NeedsChoice) << name << ": " << a.ShortDebugString();
                const int asked = unpicked.amount;
                const QString offered = produces.size() >= asked ? produces : unpicked.options.join(QString());
                QStringList distinct;
                QString told;
                for (int n = 0; n < asked; ++n) {
                    distinct << offered.mid(n, 1);
                    told += offered.mid(n, 1).repeated(a.amount() / asked);
                }
                if (produces.size() == 1) {
                    told = produces.repeated(a.amount());
                }
                const ManaTapResult tap = tapper.check(card, a.ability_index(), distinct, key);
                ASSERT_EQ(tap.status, ManaTapResult::Done) << name << ": " << tap.reason.toStdString();
                EXPECT_EQ(sorted(tap.produced), sorted(told)) << name << ": " << a.ShortDebugString();
                const QStringList repeated(asked, distinct.first());
                EXPECT_EQ(tapper.check(card, a.ability_index(), repeated, key).status, ManaTapResult::Refused) << name;
                continue;
            }
            QStringList picks;
            for (const QChar letter : a.choose() ? produces : QString()) {
                picks << QString(letter);
            }
            if (picks.isEmpty()) {
                // A replacement that fixes the colour (Contamination) leaves the tap asking: any answer adds that.
                picks << (unpicked.status == ManaTapResult::NeedsChoice && bonus.isEmpty() ? unpicked.options.first()
                                                                                           : QString());
            }
            for (const QString &pick : std::as_const(picks)) {
                QStringList choice;
                for (int n = 0; !pick.isEmpty() && n < (a.combination() ? a.amount() : 1); ++n) {
                    choice << pick;
                }
                ManaTapResult tap = tapper.check(card, a.ability_index(), choice, key);
                if (!bonus.isEmpty() && tap.status == ManaTapResult::NeedsChoice) {
                    EXPECT_TRUE(tap.options.contains(bonus)) << name; // the bonus's own colour is asked for
                    choice << bonus;
                    tap = tapper.check(card, a.ability_index(), choice, key);
                }
                ASSERT_EQ(tap.status, ManaTapResult::Done) << name << " " << pick.toStdString() << ": "
                                                           << a.ShortDebugString() << " " << tap.reason.toStdString();
                const QString told = a.choose() ? pick.repeated(a.amount()) : produces.repeated(a.amount());
                EXPECT_EQ(sorted(tap.produced), sorted(told + bonus)) << name << ": " << a.ShortDebugString();
            }
        }
        for (int i = 0; i < 4; ++i) {
            if (tapper.check(card, i, {}).status != ManaTapResult::Refused) {
                EXPECT_TRUE(usable.contains(i)) << name << ": ability " << i << " taps but isn't shown as usable";
            }
        }
    }

    static QPair<int, int> keyOf(const Server_Card *card)
    {
        return {card->getZone()->getPlayer()->getPlayerId(), card->getId()};
    }

    /// What every client shows for @p card; fails when they differ or were told nothing.
    ServerInfo_CardMana shownMana(const Server_Card *card)
    {
        const QPair<int, int> key = keyOf(card);
        EXPECT_TRUE(uis[0]->shown.contains(key)) << card->getName().toStdString() << " was told no mana";
        for (int viewer = 1; viewer < 3; ++viewer) {
            EXPECT_EQ(uis[viewer]->shown.value(key).SerializeAsString(), uis[0]->shown.value(key).SerializeAsString());
        }
        return uis[0]->shown.value(key);
    }

    /// The one ability of @p mana that adds @p produces.
    static ServerInfo_CardMana::Ability ability(const ServerInfo_CardMana &mana, const char *produces)
    {
        for (const auto &a : mana.abilities()) {
            if (a.produces() == produces) {
                return a;
            }
        }
        ADD_FAILURE() << "no ability producing " << produces << " in " << mana.ShortDebugString();
        return {};
    }

    /// Each usable ability shown for @p card is one checkAny() offers for it.
    void expectOfferedByCheckAny(Server_Card *card)
    {
        ASSERT_FALSE(card->getTapped());
        const ServerInfo_CardMana mana = shownMana(card);
        const ManaTapper tapper(game, players[0], server.library);
        const ManaTapResult offered = tapper.checkAny(card, {});
        for (const auto &a : mana.abilities()) {
            if (a.refusal() != ServerInfo_CardMana::NONE) {
                continue;
            }
            const QString produces = QString::fromStdString(a.produces());
            const QString key = QString::fromStdString(a.ability_key());
            bool found = false;
            if (offered.status == ManaTapResult::Done) {
                QString added = offered.produced;
                QString told = a.choose() ? produces : produces.repeated(a.amount());
                std::sort(added.begin(), added.end());
                std::sort(told.begin(), told.end());
                found = added == told && offered.abilityIndex == a.ability_index() && offered.abilityKey == key;
            }
            for (const ManaChoiceOption &option : offered.detailedOptions) {
                // A choice is offered letter by letter.
                const bool sameMana = a.choose() ? produces.contains(option.mana) : option.mana == produces;
                found = found || (sameMana && option.amount == a.amount() && option.abilityIndex == a.ability_index() &&
                                  option.abilityKey == key);
            }
            EXPECT_TRUE(found) << card->getName().toStdString() << ": " << a.ShortDebugString();
        }
    }

    /// Every client that followed the events shows for each permanent what it would get if it rejoined now.
    void expectSameAsRejoining()
    {
        for (int viewer = 0; viewer < 3; ++viewer) {
            for (Server_Player *owner : players) {
                ServerInfo_Zone info;
                zone(owner, ZoneNames::TABLE)->getInfo(&info, viewer < 2 ? players[viewer] : nullptr, false);
                for (const ServerInfo_Card &card : info.card_list()) {
                    const QPair<int, int> key{owner->getPlayerId(), card.id()};
                    EXPECT_EQ(uis[viewer]->shown.contains(key), card.has_mana()) << "card " << card.id();
                    EXPECT_EQ(uis[viewer]->shown.value(key).SerializeAsString(), card.mana().SerializeAsString())
                        << "viewer " << viewer << ", card " << card.id();
                }
            }
        }
    }
};

TEST_F(CardManaSummaryTest, ABasicLandHasOneAbility)
{
    Server_Card *grove = put(players[0], "Test Grove", ZoneNames::TABLE);
    ASSERT_NE(grove, nullptr);
    const ServerInfo_CardMana mana = shownMana(grove);
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_EQ(mana.abilities(0).produces(), "G");
    EXPECT_TRUE(mana.abilities(0).taps());
    EXPECT_FALSE(mana.abilities(0).untaps());
    EXPECT_FALSE(mana.abilities(0).choose());
    EXPECT_EQ(mana.abilities(0).amount(), 1);
    EXPECT_EQ(mana.abilities(0).refusal(), ServerInfo_CardMana::NONE);
    EXPECT_FALSE(mana.unmodelled());
    expectOfferedByCheckAny(grove);
}

TEST_F(CardManaSummaryTest, ATwoColourLandIsAChoiceInWubrgOrder)
{
    Server_Card *tower = put(players[0], "Test Tower", ZoneNames::TABLE);
    ASSERT_NE(tower, nullptr);
    const ServerInfo_CardMana mana = shownMana(tower);
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_EQ(mana.abilities(0).produces(), "WU");
    EXPECT_TRUE(mana.abilities(0).choose());
    EXPECT_EQ(mana.abilities(0).amount(), 1);
    expectOfferedByCheckAny(tower);
}

TEST_F(CardManaSummaryTest, ATwoColourlessRockAddsBoth)
{
    Server_Card *ring = put(players[0], "Test Ring", ZoneNames::TABLE);
    ASSERT_NE(ring, nullptr);
    const ServerInfo_CardMana mana = shownMana(ring);
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_EQ(mana.abilities(0).produces(), "C");
    EXPECT_EQ(mana.abilities(0).amount(), 2);
    EXPECT_FALSE(mana.abilities(0).choose());
    expectOfferedByCheckAny(ring);
}

TEST_F(CardManaSummaryTest, ASignetSaysItsOwnManaCostAndIsUsableWithAnEmptyPool)
{
    Server_Card *signet = put(players[0], "Test Signet", ZoneNames::TABLE);
    ASSERT_NE(signet, nullptr);
    const ServerInfo_CardMana mana = shownMana(signet);
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_EQ(mana.abilities(0).produces(), "WU");
    EXPECT_FALSE(mana.abilities(0).choose());
    EXPECT_EQ(mana.abilities(0).mana_cost(), "{1}");
    EXPECT_EQ(mana.abilities(0).refusal(), ServerInfo_CardMana::NONE);

    // checkAny() offers it once the pool can pay.
    Server_Card *grove = put(players[0], "Test Grove", ZoneNames::TABLE);
    ASSERT_NE(grove, nullptr);
    GameCommand command;
    command.MutableExtension(Command_TapForMana::ext)->set_card_id(grove->getId());
    send(players[0], command);
    expectOfferedByCheckAny(signet);
}

TEST_F(CardManaSummaryTest, APainLandListsTheFreeAbilityFirst)
{
    Server_Card *pain = put(players[0], "Test Pain", ZoneNames::TABLE);
    ASSERT_NE(pain, nullptr);
    const ServerInfo_CardMana mana = shownMana(pain);
    ASSERT_EQ(mana.abilities_size(), 2);
    EXPECT_EQ(mana.abilities(0).produces(), "C");
    EXPECT_EQ(mana.abilities(0).ability_index(), 1);
    EXPECT_EQ(mana.abilities(0).self_damage(), 0);
    EXPECT_EQ(mana.abilities(1).produces(), "WU");
    EXPECT_EQ(mana.abilities(1).ability_index(), 0);
    EXPECT_EQ(mana.abilities(1).self_damage(), 1);
    expectOfferedByCheckAny(pain);
}

TEST_F(CardManaSummaryTest, ATreasureSacrificesItself)
{
    Server_Card *hoard = put(players[0], "Test Hoard", ZoneNames::TABLE);
    ASSERT_NE(hoard, nullptr);
    const ServerInfo_CardMana mana = shownMana(hoard);
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_EQ(mana.abilities(0).produces(), "WUBRG");
    EXPECT_TRUE(mana.abilities(0).choose());
    EXPECT_TRUE(mana.abilities(0).sacrifices_self());
    expectOfferedByCheckAny(hoard);
}

TEST_F(CardManaSummaryTest, AManaCreatureIsSickUntilItsControllersNextTurn)
{
    Server_Card *elf = put(players[0], "Test Elf", ZoneNames::TABLE);
    ASSERT_NE(elf, nullptr);
    ASSERT_TRUE(elf->getSummoningSick());
    EXPECT_EQ(ability(shownMana(elf), "G").refusal(), ServerInfo_CardMana::SUMMONING_SICK);

    nextTurn(); // the opponent's turn
    nextTurn();
    ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
    EXPECT_EQ(ability(shownMana(elf), "G").refusal(), ServerInfo_CardMana::NONE);
    expectOfferedByCheckAny(elf);
    expectSameAsRejoining();
}

TEST_F(CardManaSummaryTest, AnUntapManaCreatureIsSickUntilItsControllersNextTurn)
{
    Server_Card *untapper = put(players[0], "Test Untapper", ZoneNames::TABLE);
    ASSERT_NE(untapper, nullptr);
    ASSERT_TRUE(untapper->getSummoningSick());
    const ServerInfo_CardMana sickMana = shownMana(untapper);
    ASSERT_EQ(sickMana.abilities_size(), 1);
    EXPECT_FALSE(sickMana.abilities(0).taps());
    EXPECT_TRUE(sickMana.abilities(0).untaps());
    EXPECT_EQ(sickMana.abilities(0).mana_cost(), "{2}");
    EXPECT_EQ(sickMana.abilities(0).refusal(), ServerInfo_CardMana::SUMMONING_SICK);
    EXPECT_FALSE(sickMana.unmodelled());

    bool hasManualOnly = true;
    const ManaTapper tapper(game, players[0], server.library);
    EXPECT_TRUE(tapper.autoTapSources(nullptr, {}, &hasManualOnly, nullptr).isEmpty());
    EXPECT_FALSE(hasManualOnly);

    nextTurn(); // the opponent's turn
    nextTurn();
    ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
    const ServerInfo_CardMana readyMana = shownMana(untapper);
    ASSERT_EQ(readyMana.abilities_size(), 1);
    EXPECT_FALSE(readyMana.abilities(0).taps());
    EXPECT_TRUE(readyMana.abilities(0).untaps());
    EXPECT_EQ(readyMana.abilities(0).refusal(), ServerInfo_CardMana::NONE);

    hasManualOnly = false;
    EXPECT_TRUE(tapper.autoTapSources(nullptr, {}, &hasManualOnly, nullptr).isEmpty());
    EXPECT_TRUE(hasManualOnly);
    expectSameAsRejoining();
}

TEST_F(CardManaSummaryTest, AnUnmodelledDryRunAbilityEmitsNoStubEntry)
{
    Server_Card *uncolor = put(players[0], "Test Uncolor", ZoneNames::TABLE);
    ASSERT_NE(uncolor, nullptr);
    const ServerInfo_CardMana mana = shownMana(uncolor);
    EXPECT_TRUE(mana.unmodelled());
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_EQ(mana.abilities(0).produces(), "C");
    EXPECT_EQ(mana.abilities(0).amount(), 1);
    EXPECT_EQ(mana.abilities(0).refusal(), ServerInfo_CardMana::NONE);
    expectSameAsTheTap(uncolor);
}

TEST_F(CardManaSummaryTest, AConditionIsReportedAndSentOncePerFlip)
{
    Server_Card *ruin = put(players[0], "Test Ruin", ZoneNames::TABLE);
    ASSERT_NE(ruin, nullptr);
    EXPECT_EQ(ability(shownMana(ruin), "U").refusal(), ServerInfo_CardMana::CONDITION_FALSE);
    EXPECT_TRUE(ability(shownMana(ruin), "U").dynamic());

    uis[0]->entries.clear();
    Server_Card *steppe = put(players[0], "Test Steppe", ZoneNames::TABLE);
    ASSERT_NE(steppe, nullptr);
    EXPECT_EQ(ability(shownMana(ruin), "U").refusal(), ServerInfo_CardMana::NONE);
    EXPECT_EQ(uis[0]->entries.value(keyOf(ruin)), 1);
    expectOfferedByCheckAny(ruin);

    uis[0]->entries.clear();
    moveByCommand(players[0], steppe, ZoneNames::GRAVE);
    EXPECT_EQ(ability(shownMana(ruin), "U").refusal(), ServerInfo_CardMana::CONDITION_FALSE);
    EXPECT_EQ(uis[0]->entries.value(keyOf(ruin)), 1);
}

TEST_F(CardManaSummaryTest, AGrantedAbilityComesAndGoesWithItsSource)
{
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bear->setSummoningSick(false);
    EXPECT_EQ(shownMana(bear).abilities_size(), 0);
    Server_Card *grant = put(players[0], "Test Grant", ZoneNames::TABLE);
    ASSERT_NE(grant, nullptr);
    const ServerInfo_CardMana mana = shownMana(bear);
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_FALSE(mana.abilities(0).ability_key().empty());
    expectOfferedByCheckAny(bear);

    uis[0]->entries.clear();
    moveByCommand(players[0], grant, ZoneNames::GRAVE);
    EXPECT_EQ(uis[0]->entries.value(keyOf(bear)), 1);
    EXPECT_EQ(shownMana(bear).abilities_size(), 0);
}

TEST_F(CardManaSummaryTest, TappingAndUntappingSendNothing)
{
    Server_Card *grove = put(players[0], "Test Grove", ZoneNames::TABLE);
    ASSERT_NE(grove, nullptr);
    uis[0]->entries.clear();
    tapAttr(grove, true);
    ASSERT_TRUE(grove->getTapped());
    tapAttr(grove, false);
    EXPECT_TRUE(uis[0]->entries.isEmpty());
    EXPECT_EQ(ability(shownMana(grove), "G").refusal(), ServerInfo_CardMana::NONE);
}

TEST_F(CardManaSummaryTest, AFaceDownCardHasNoMana)
{
    Server_Card *tower = put(players[0], "Test Tower", ZoneNames::TABLE);
    ASSERT_NE(tower, nullptr);
    turnFace(tower, true);
    ASSERT_TRUE(tower->getFaceDown());
    for (const auto *ui : uis) {
        EXPECT_FALSE(ui->shown.contains(keyOf(tower))); // the server clears it: nothing is left to the client
    }
    // Something else changes the board: the face-down card is still told nothing.
    put(players[0], "Test Grove", ZoneNames::TABLE);
    EXPECT_FALSE(uis[0]->shown.contains(keyOf(tower)));
    expectSameAsRejoining();

    turnFace(tower, false);
    EXPECT_EQ(shownMana(tower).abilities_size(), 1);
    expectSameAsRejoining();
}

TEST_F(CardManaSummaryTest, ACardThatLeavesTheTableIsCleared)
{
    Server_Card *tower = put(players[0], "Test Tower", ZoneNames::TABLE);
    ASSERT_NE(tower, nullptr);
    const QPair<int, int> key = keyOf(tower);
    for (auto *ui : uis) {
        ASSERT_TRUE(ui->shown.contains(key));
        ui->entries.clear();
    }
    moveByCommand(players[0], tower, ZoneNames::GRAVE);
    for (const auto *ui : uis) {
        EXPECT_EQ(ui->entries.value(key), 1);
        EXPECT_FALSE(ui->shown.contains(key));
    }
    // Told once.
    put(players[0], "Test Grove", ZoneNames::TABLE);
    EXPECT_EQ(uis[0]->entries.value(key), 1);
}

TEST_F(CardManaSummaryTest, AControlChangeClearsTheOldSeat)
{
    Server_Card *tower = put(players[0], "Test Tower", ZoneNames::TABLE);
    ASSERT_NE(tower, nullptr);
    const QPair<int, int> key = keyOf(tower);
    giveControl(players[0], tower, players[1]);
    for (const auto *ui : uis) {
        EXPECT_FALSE(ui->shown.contains(key));
    }
    EXPECT_EQ(shownMana(tower).abilities_size(), 1);
    expectSameAsRejoining();
}

TEST_F(CardManaSummaryTest, TwoGatesStayTwoEntriesWhateverTheyAnswer)
{
    Server_Card *twin = put(players[0], "Test Twin", ZoneNames::TABLE);
    ASSERT_NE(twin, nullptr);
    EXPECT_EQ(shownMana(twin).abilities_size(), 2); // both unmet
    ASSERT_NE(put(players[0], "Test Steppe", ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(players[0], "Test Grove", ZoneNames::TABLE), nullptr);
    EXPECT_EQ(shownMana(twin).abilities_size(), 2); // both met
    expectSameAsTheTap(twin);
}

// The board changes inside one BoardEvalScope, where an answer cached before the change must not be given after it.

TEST_F(CardManaSummaryTest, OneScopeSeesACardEnterAndLeave)
{
    Server_Card *ruin = put(players[0], "Test Ruin", ZoneNames::TABLE);
    ASSERT_NE(ruin, nullptr);
    serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_EQ(saysNow(ruin), "U CONDITION_FALSE");
    Server_Card *steppe = put(players[0], "Test Steppe", ZoneNames::TABLE);
    ASSERT_NE(steppe, nullptr);
    EXPECT_EQ(saysNow(ruin), "U NONE");
    moveByCommand(players[0], steppe, ZoneNames::GRAVE);
    EXPECT_EQ(saysNow(ruin), "U CONDITION_FALSE");
}

TEST_F(CardManaSummaryTest, OneScopeSeesAControlChange)
{
    Server_Card *ruin = put(players[0], "Test Ruin", ZoneNames::TABLE);
    Server_Card *steppe = put(players[0], "Test Steppe", ZoneNames::TABLE);
    ASSERT_NE(ruin, nullptr);
    ASSERT_NE(steppe, nullptr);
    serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_EQ(saysNow(ruin), "U NONE");
    giveControl(players[0], steppe, players[1]);
    EXPECT_EQ(saysNow(ruin), "U CONDITION_FALSE");
    giveControl(players[1], steppe, players[0]);
    EXPECT_EQ(saysNow(ruin), "U NONE");
}

TEST_F(CardManaSummaryTest, OneScopeSeesAStaticAbilityComeAndGo)
{
    Server_Card *ring = put(players[0], "Test Ring", ZoneNames::TABLE);
    ASSERT_NE(ring, nullptr);
    serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_EQ(saysNow(ring), "C NONE");
    Server_Card *mute = put(players[0], "Test Mute", ZoneNames::TABLE);
    ASSERT_NE(mute, nullptr);
    EXPECT_EQ(saysNow(ring), "");
    mute->setFaceDown(true); // its static is gone while it is face down
    EXPECT_EQ(saysNow(ring), "C NONE");
    mute->setFaceDown(false);
    EXPECT_EQ(saysNow(ring), "");
    moveByCommand(players[0], mute, ZoneNames::GRAVE);
    EXPECT_EQ(saysNow(ring), "C NONE");
}

TEST_F(CardManaSummaryTest, OneScopeSeesFaceDownAndUp)
{
    Server_Card *ruin = put(players[0], "Test Ruin", ZoneNames::TABLE);
    Server_Card *steppe = put(players[0], "Test Steppe", ZoneNames::TABLE);
    ASSERT_NE(ruin, nullptr);
    ASSERT_NE(steppe, nullptr);
    serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_EQ(saysNow(ruin), "U NONE");
    steppe->setFaceDown(true);
    EXPECT_EQ(saysNow(ruin), "U CONDITION_FALSE");
    EXPECT_EQ(saysNow(steppe), "nothing");
    steppe->setFaceDown(false);
    EXPECT_EQ(saysNow(ruin), "U NONE");
    EXPECT_EQ(saysNow(steppe), "W NONE");
}

TEST_F(CardManaSummaryTest, OneScopeSeesACopy)
{
    Server_Card *ruin = put(players[0], "Test Ruin", ZoneNames::TABLE);
    Server_Card *grove = put(players[0], "Test Grove", ZoneNames::TABLE);
    ASSERT_NE(ruin, nullptr);
    ASSERT_NE(grove, nullptr);
    serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_EQ(saysNow(ruin), "U CONDITION_FALSE");
    EXPECT_EQ(saysNow(grove), "G NONE");
    grove->setCopyOf("Test Steppe");
    EXPECT_EQ(saysNow(ruin), "U NONE");
    EXPECT_EQ(saysNow(grove), "W NONE");
    grove->setCopyOf(QString());
    EXPECT_EQ(saysNow(ruin), "U CONDITION_FALSE");
    EXPECT_EQ(saysNow(grove), "G NONE");
}

TEST_F(CardManaSummaryTest, OneScopeSeesAFaceSwitch)
{
    Server_Card *ruin = put(players[0], "Test Ruin", ZoneNames::TABLE);
    Server_Card *front = put(players[0], "Test Front", ZoneNames::TABLE);
    ASSERT_NE(ruin, nullptr);
    ASSERT_NE(front, nullptr);
    serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_EQ(saysNow(ruin), "U CONDITION_FALSE");
    front->setActiveFace("Test Back");
    EXPECT_EQ(saysNow(ruin), "U NONE");
    front->setActiveFace(QString());
    EXPECT_EQ(saysNow(ruin), "U CONDITION_FALSE");
}

TEST_F(CardManaSummaryTest, OneScopeSeesAnUndo)
{
    Server_Card *vault = put(players[0], "Test Vault", ZoneNames::TABLE);
    Server_Card *nugget = put(players[0], "Test Nugget", ZoneNames::TABLE);
    ASSERT_NE(vault, nullptr);
    ASSERT_NE(nugget, nullptr);
    serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_EQ(saysNow(vault), "R NONE");
    tapForMana(nugget);
    ASSERT_NE(nugget->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_EQ(saysNow(vault), "R CONDITION_FALSE");
    GameCommand undo;
    undo.MutableExtension(Command_UndoMana::ext);
    send(players[0], undo);
    EXPECT_EQ(saysNow(vault), "R NONE");
}

TEST_F(CardManaSummaryTest, OneScopeSeesAZoneCleared)
{
    ASSERT_NE(put(players[0], "Test Mute", ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(players[0], "Test Steppe", ZoneNames::TABLE), nullptr);
    Server_Card *ring = put(players[1], "Test Ring", ZoneNames::TABLE);
    Server_Card *spy = put(players[1], "Test Spy", ZoneNames::TABLE);
    ASSERT_NE(ring, nullptr);
    ASSERT_NE(spy, nullptr);
    serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_EQ(saysNow(ring), "");
    EXPECT_EQ(saysNow(spy), "R NONE");
    zone(players[0], ZoneNames::TABLE)->clear();
    EXPECT_EQ(saysNow(ring), "C NONE");
    EXPECT_EQ(saysNow(spy), "R CONDITION_FALSE");
}

TEST_F(CardManaSummaryTest, ARejoiningClientGetsWhatTheEventsSaid)
{
    for (const char *name : {"Test Grove", "Test Tower", "Test Signet", "Test Elf", "Test Ruin", "Test Bear",
                             "Test Grant", "Test Drawland"}) {
        ASSERT_NE(put(players[0], name, ZoneNames::TABLE), nullptr);
    }
    ASSERT_NE(put(players[1], "Test Pain", ZoneNames::TABLE), nullptr);
    EXPECT_EQ(uis[0]->shown.size(), 9);
    expectSameAsRejoining();
}

TEST_F(CardManaSummaryTest, AnAbilityTheServerDoesNotModelIsSaid)
{
    Server_Card *drawland = put(players[0], "Test Drawland", ZoneNames::TABLE);
    ASSERT_NE(drawland, nullptr);
    const ServerInfo_CardMana mana = shownMana(drawland);
    EXPECT_TRUE(mana.unmodelled());
    ASSERT_EQ(mana.abilities_size(), 1);
    EXPECT_EQ(mana.abilities(0).produces(), "C");
}

TEST_F(CardManaSummaryTest, EachUsableAbilityIsOneCheckAnyOffers)
{
    QList<Server_Card *> cards;
    for (const char *name : {"Test Grove", "Test Tower", "Test Ring", "Test Signet", "Test Pain", "Test Hoard",
                             "Test Elf", "Test Ruin", "Test Bear", "Test Grant", "Test Steppe"}) {
        cards.append(put(players[0], name, ZoneNames::TABLE));
        ASSERT_NE(cards.last(), nullptr);
    }
    nextTurn();
    nextTurn();
    // The Signet's own {1} must be in the pool for checkAny() to offer it.
    GameCommand command;
    command.MutableExtension(Command_TapForMana::ext)
        ->set_card_id(put(players[0], "Test Grove", ZoneNames::TABLE)->getId());
    send(players[0], command);

    int usable = 0;
    for (Server_Card *card : cards) {
        if (!card->getTapped() && uis[0]->shown.value(keyOf(card)).abilities_size() > 0) {
            expectOfferedByCheckAny(card);
            ++usable;
        }
    }
    EXPECT_EQ(usable, 10); // every one of them but Test Grant, which only gives the ability
}

TEST_F(CardManaSummaryTest, AScriptlessCardIsToldNothing)
{
    Server_Card *blank = put(players[0], "Test Blank", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(blank, nullptr);
    ASSERT_NE(bear, nullptr);
    EXPECT_FALSE(uis[0]->shown.contains(keyOf(blank))); // absent: the server says nothing
    EXPECT_EQ(shownMana(bear).abilities_size(), 0);     // present and empty: it makes no mana
    expectSameAsRejoining();
}

TEST_F(CardManaSummaryTest, AUsedUpActivationLimitAndAWrongPhaseAreSaid)
{
    Server_Card *once = put(players[0], "Test Once", ZoneNames::TABLE);
    Server_Card *combat = put(players[0], "Test Combat", ZoneNames::TABLE);
    ASSERT_NE(once, nullptr);
    ASSERT_NE(combat, nullptr);
    EXPECT_EQ(ability(shownMana(combat), "G").refusal(), ServerInfo_CardMana::WRONG_TIME);
    expectSameAsTheTap(combat);

    tapForMana(once);
    tapAttr(once, false);
    EXPECT_EQ(ability(shownMana(once), "G").refusal(), ServerInfo_CardMana::LIMIT_REACHED);
    expectSameAsTheTap(once);
}

// #4886: the summary goes to everyone, so it may not tell which cards are in a library or hand.
TEST_F(CardManaSummaryTest, AMillCostDoesNotTellTheTopCard)
{
    Server_Card *miller = put(players[0], "Test Miller", ZoneNames::TABLE);
    ASSERT_NE(miller, nullptr);
    ASSERT_NE(put(players[1], "Test Warden", ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(players[1], "Test Militant", ZoneNames::TABLE), nullptr);
    stackTop("Test Grove");
    const ServerInfo_CardMana land = shownMana(miller);
    EXPECT_FALSE(land.unmodelled());
    EXPECT_EQ(ability(land, "C").amount(), 1);
    EXPECT_EQ(ability(land, "C").refusal(), ServerInfo_CardMana::NONE);
    expectSameAsTheTap(miller);

    const int told = uis[1]->entries.value(keyOf(miller));
    for (const char *name : {"Test Bear", "Test Zap", "Test Steppe"}) {
        stackTop(name);
        EXPECT_EQ(shownMana(miller).SerializeAsString(), land.SerializeAsString()) << name;
        EXPECT_EQ(uis[1]->entries.value(keyOf(miller)), told) << name;
    }
    expectSameAsRejoining();
    stackTop("Test Bear");
    expectTheTapRefuses(miller);
    stackTop("Test Zap");
    expectTheTapRefuses(miller);
}

TEST_F(CardManaSummaryTest, AMillCostStillNeedsTheCards)
{
    Server_Card *miller = put(players[0], "Test Miller", ZoneNames::TABLE);
    ASSERT_NE(miller, nullptr);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    while (!deck->getCards().isEmpty()) {
        slip(players[0], deck->getCards().first()->getName(), ZoneNames::HAND, 0);
    }
    recompute();
    EXPECT_EQ(ability(shownMana(miller), "C").refusal(), ServerInfo_CardMana::CANNOT_PAY);
}

TEST_F(CardManaSummaryTest, AWholeHandDiscardDoesNotTellTheHand)
{
    Server_Card *gem = put(players[0], "Test Gem", ZoneNames::TABLE);
    ASSERT_NE(gem, nullptr);
    ASSERT_NE(put(players[1], "Test Warden", ZoneNames::TABLE), nullptr);
    setHand({"Test Grove", "Test Steppe"});
    const ServerInfo_CardMana lands = shownMana(gem);
    EXPECT_FALSE(lands.unmodelled());
    ASSERT_EQ(lands.abilities_size(), 1);
    EXPECT_EQ(lands.abilities(0).amount(), 3);

    const int told = uis[1]->entries.value(keyOf(gem));
    setHand({"Test Grove", "Test Lizard"}); // madness and the Warden both exile it
    EXPECT_EQ(shownMana(gem).SerializeAsString(), lands.SerializeAsString());
    EXPECT_EQ(uis[1]->entries.value(keyOf(gem)), told);
    expectTheTapRefuses(gem);
}

TEST_F(CardManaSummaryTest, AFilteredHandCostAsksOnlyForEnoughCards)
{
    Server_Card *altar = put(players[0], "Test Altar", ZoneNames::TABLE);
    Server_Card *bloom = put(players[0], "Test Bloom", ZoneNames::TABLE);
    ASSERT_NE(altar, nullptr);
    ASSERT_NE(bloom, nullptr);
    for (Server_Card *card : {altar, bloom}) {
        setHand({"Test Bear"});
        const ServerInfo_CardMana creature = shownMana(card);
        ASSERT_EQ(creature.abilities_size(), 1);
        EXPECT_EQ(creature.abilities(0).refusal(), ServerInfo_CardMana::NONE);
        const int told = uis[1]->entries.value(keyOf(card));
        setHand({"Test Grove"});
        EXPECT_EQ(shownMana(card).SerializeAsString(), creature.SerializeAsString()) << card->getName().toStdString();
        EXPECT_EQ(uis[1]->entries.value(keyOf(card)), told);
        EXPECT_EQ(ManaTapper(game, players[0], server.library).check(card, 0, {}).status, ManaTapResult::Refused);
        setHand({}); // how many cards there are is public
        EXPECT_EQ(shownMana(card).abilities(0).refusal(), ServerInfo_CardMana::CANNOT_PAY);
    }
}

TEST_F(CardManaSummaryTest, AGraveyardCostStillReadsTheGraveyard)
{
    Server_Card *tomb = put(players[0], "Test Tomb", ZoneNames::TABLE);
    ASSERT_NE(tomb, nullptr);
    ASSERT_NE(put(players[0], "Test Grove", ZoneNames::GRAVE), nullptr);
    EXPECT_EQ(ability(shownMana(tomb), "B").refusal(), ServerInfo_CardMana::CANNOT_PAY);
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::GRAVE), nullptr);
    EXPECT_EQ(ability(shownMana(tomb), "B").refusal(), ServerInfo_CardMana::NONE);
}

class CardManaSummaryForgeTest : public CardManaSummaryTest
{
protected:
    void SetUp() override
    {
        if (forgeFolder().isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        CardManaSummaryTest::SetUp();
    }

    Server_Card *onTable(const char *name, int seat = 0)
    {
        Server_Card *card = put(players[seat], name, ZoneNames::TABLE);
        if (card) {
            card->setTapped(false); // some enter tapped
            card->setSummoningSick(false);
            recompute();
        }
        return card;
    }

    void attach(Server_Card *aura, const Server_Card *host)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_AttachCard::ext);
        cmd->set_start_zone(ZoneNames::TABLE);
        cmd->set_card_id(aura->getId());
        cmd->set_target_player_id(players[0]->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(host->getId());
        send(players[0], command);
    }

    /// The summary's only ability.
    ServerInfo_CardMana::Ability only(const Server_Card *card)
    {
        const ServerInfo_CardMana mana = shownMana(card);
        EXPECT_EQ(mana.abilities_size(), 1) << mana.ShortDebugString();
        EXPECT_FALSE(mana.unmodelled()) << mana.ShortDebugString();
        return mana.abilities_size() > 0 ? mana.abilities(0) : ServerInfo_CardMana::Ability();
    }
};

TEST_F(CardManaSummaryForgeTest, ACounterCostNeedsTheCounters)
{
    Server_Card *creek = onTable("Vivid Creek");
    Server_Card *prism = onTable("Pentad Prism");
    ASSERT_NE(creek, nullptr);
    ASSERT_NE(prism, nullptr);
    setCounters(creek, "CHARGE", 0);
    setCounters(prism, "CHARGE", 0);
    EXPECT_EQ(ability(shownMana(creek), "U").refusal(), ServerInfo_CardMana::NONE);
    EXPECT_EQ(ability(shownMana(creek), "WUBRG").refusal(), ServerInfo_CardMana::CANNOT_PAY);
    EXPECT_EQ(only(prism).refusal(), ServerInfo_CardMana::CANNOT_PAY);
    expectSameAsTheTap(creek);
    expectSameAsTheTap(prism);

    setCounters(creek, "CHARGE", 1);
    setCounters(prism, "CHARGE", 1);
    EXPECT_EQ(ability(shownMana(creek), "WUBRG").refusal(), ServerInfo_CardMana::NONE);
    EXPECT_EQ(only(prism).refusal(), ServerInfo_CardMana::NONE);
    expectSameAsTheTap(creek);
    expectSameAsTheTap(prism);
}

TEST_F(CardManaSummaryForgeTest, AnAmountOfZeroKeepsTheEntry)
{
    Server_Card *cradle = onTable("Gaea's Cradle");
    ASSERT_NE(cradle, nullptr);
    EXPECT_EQ(only(cradle).produces(), "G");
    EXPECT_EQ(only(cradle).amount(), 0);
    EXPECT_TRUE(only(cradle).dynamic());
    EXPECT_EQ(only(cradle).refusal(), ServerInfo_CardMana::NONE);
    expectSameAsTheTap(cradle);

    ASSERT_NE(onTable("Test Bear"), nullptr);
    EXPECT_EQ(only(cradle).amount(), 1);
    expectSameAsTheTap(cradle);
}

TEST_F(CardManaSummaryForgeTest, AControlChangeCountsTheNewControllersCreatures)
{
    Server_Card *cradle = onTable("Gaea's Cradle");
    ASSERT_NE(cradle, nullptr);
    ASSERT_NE(onTable("Test Bear", 1), nullptr);
    ASSERT_NE(onTable("Test Bear", 1), nullptr);
    EXPECT_EQ(only(cradle).amount(), 0);

    giveControl(players[0], cradle, players[1]);
    EXPECT_EQ(only(cradle).amount(), 2);
    expectSameAsRejoining();
}

TEST_F(CardManaSummaryForgeTest, NothingToCopyKeepsTheEntry)
{
    Server_Card *orchard = onTable("Exotic Orchard");
    ASSERT_NE(orchard, nullptr);
    EXPECT_EQ(only(orchard).produces(), "");
    EXPECT_EQ(only(orchard).amount(), 0);
    EXPECT_TRUE(only(orchard).dynamic());
    EXPECT_EQ(only(orchard).refusal(), ServerInfo_CardMana::OTHER);
    expectSameAsTheTap(orchard);

    ASSERT_NE(onTable("Forest", 1), nullptr);
    EXPECT_EQ(only(orchard).produces(), "G");
    EXPECT_EQ(only(orchard).amount(), 1);
    EXPECT_EQ(only(orchard).refusal(), ServerInfo_CardMana::NONE);
    expectSameAsTheTap(orchard);
}

TEST_F(CardManaSummaryForgeTest, AnAmountThePickDecidesIsLeftOpen)
{
    Server_Card *chain = onTable("Food Chain");
    ASSERT_NE(chain, nullptr);
    EXPECT_EQ(only(chain).produces(), "WUBRG");
    EXPECT_EQ(only(chain).amount(), 0);
    EXPECT_TRUE(only(chain).dynamic());
    EXPECT_EQ(only(chain).refusal(), ServerInfo_CardMana::CANNOT_PAY);
    expectSameAsTheTap(chain);

    ASSERT_NE(onTable("Test Bear"), nullptr);
    EXPECT_EQ(only(chain).amount(), 0);
    EXPECT_EQ(only(chain).refusal(), ServerInfo_CardMana::NONE);
    expectSameAsTheTap(chain);
}

TEST_F(CardManaSummaryForgeTest, AProduceManaReplacementShowsInWhatIsProduced)
{
    Server_Card *forest = onTable("Forest");
    ASSERT_NE(forest, nullptr);
    EXPECT_EQ(only(forest).produces(), "G");
    EXPECT_EQ(only(forest).amount(), 1);

    Server_Card *reflection = onTable("Mana Reflection");
    ASSERT_NE(reflection, nullptr);
    EXPECT_EQ(only(forest).produces(), "G");
    EXPECT_EQ(only(forest).amount(), 2);
    EXPECT_TRUE(only(forest).dynamic());
    expectSameAsTheTap(forest);
    moveByCommand(players[0], reflection, ZoneNames::GRAVE);
    EXPECT_EQ(only(forest).amount(), 1);

    ASSERT_NE(onTable("Contamination"), nullptr);
    EXPECT_EQ(only(forest).produces(), "B");
    EXPECT_EQ(only(forest).amount(), 1);
    expectSameAsTheTap(forest);
    tapForMana(forest);
    EXPECT_TRUE(forest->getTapped());
    EXPECT_EQ(players[0]->getCounters().value(ManaTapper::counterIdFor(players[0], 'B'))->getCount(), 1);
}

TEST_F(CardManaSummaryForgeTest, ATapsForManaBonusShowsInWhatIsProduced)
{
    Server_Card *forest = onTable("Forest");
    Server_Card *growth = onTable("Wild Growth");
    ASSERT_NE(forest, nullptr);
    ASSERT_NE(growth, nullptr);
    attach(growth, forest);
    ASSERT_EQ(growth->getParentCard(), forest);
    EXPECT_EQ(only(forest).produces(), "G");
    EXPECT_EQ(only(forest).amount(), 2);
    EXPECT_TRUE(only(forest).dynamic());
    expectSameAsTheTap(forest);
    tapForMana(forest);
    EXPECT_EQ(players[0]->getCounters().value(ManaTapper::counterIdFor(players[0], 'G'))->getCount(), 2);
}

TEST_F(CardManaSummaryForgeTest, ABonusWithItsOwnColourPickIsLeftOut)
{
    Server_Card *forest = onTable("Forest");
    Server_Card *ground = onTable("Fertile Ground");
    ASSERT_NE(forest, nullptr);
    ASSERT_NE(ground, nullptr);
    attach(ground, forest);
    ASSERT_EQ(ground->getParentCard(), forest);
    EXPECT_EQ(only(forest).produces(), "G");
    EXPECT_EQ(only(forest).amount(), 1);
    EXPECT_FALSE(only(forest).choose());
    EXPECT_TRUE(only(forest).dynamic());
    EXPECT_EQ(only(forest).refusal(), ServerInfo_CardMana::NONE);
    expectSameAsTheTap(forest, "R");
}

TEST_F(CardManaSummaryForgeTest, APickedColourBesideAFixedBonusSaysTheAbilitysOwnMana)
{
    Server_Card *tower = onTable("Test Tower");
    Server_Card *growth = onTable("Wild Growth");
    ASSERT_NE(tower, nullptr);
    ASSERT_NE(growth, nullptr);
    attach(growth, tower);
    ASSERT_EQ(growth->getParentCard(), tower);
    EXPECT_EQ(only(tower).produces(), "WU");
    EXPECT_EQ(only(tower).amount(), 1);
    EXPECT_TRUE(only(tower).choose());
    EXPECT_TRUE(only(tower).dynamic());
    expectSameAsTheTap(tower, "G");
}

TEST_F(CardManaSummaryTest, AnAbilityThatNeedsDifferentColoursSaysSo)
{
    Server_Card *vessel = put(players[0], "Test Vessel", ZoneNames::TABLE);
    Server_Card *tower = put(players[0], "Test Tower", ZoneNames::TABLE);
    ASSERT_NE(vessel, nullptr);
    ASSERT_NE(tower, nullptr);
    const auto shown = ability(shownMana(vessel), "WUBRG");
    EXPECT_EQ(shown.amount(), 2);
    EXPECT_TRUE(shown.choose());
    EXPECT_TRUE(shown.combination());
    EXPECT_TRUE(shown.different_colors());
    EXPECT_FALSE(ability(shownMana(tower), "WU").different_colors());
    expectSameAsTheTap(vessel);
}

TEST_F(CardManaSummaryForgeTest, EverySummaryAgreesWithTheTap)
{
    QList<Server_Card *> cards;
    for (const char *name :
         {"Forest",      "Vivid Creek", "Pentad Prism", "Gaea's Cradle", "Exotic Orchard", "Food Chain",
          "Test Signet", "Test Pain",   "Test Hoard",   "Test Ruin",     "Test Once",      "Test Combat",
          "Test Bear",   "Test Tower",  "Test Ring",    "Test Drawland", "Test Nugget",    "Test Vault",
          "Test Spy",    "Test Twin",   "Test Front",   "Test Steppe",   "Test Grove",     "Test Blank",
          "Test Grant",  "Wild Growth", "Test Vessel"}) {
        cards.append(onTable(name));
        ASSERT_NE(cards.last(), nullptr);
    }
    // Only these have nothing to say; any other card without mana is a summary gone missing.
    const QStringList silent = {"Test Blank"};
    for (Server_Card *card : QList<Server_Card *>(cards)) {
        const bool shown = uis[0]->shown.contains(keyOf(card));
        EXPECT_EQ(shown, !silent.contains(card->getName())) << card->getName().toStdString();
        if (!shown) {
            cards.removeOne(card);
        }
    }
    cards.append(put(players[0], "Test Elf", ZoneNames::TABLE)); // summoning sick
    // The Signet's own {1}, so checkAny() and the tap can pay it.
    tapForMana(onTable("Test Grove"));
    const auto checkAll = [&] {
        for (Server_Card *card : std::as_const(cards)) {
            expectSameAsTheTap(card);
        }
        expectSameAsRejoining();
    };
    checkAll(); // Test Grant gives the creatures an ability

    Server_Card *reflection = onTable("Mana Reflection");
    ASSERT_NE(reflection, nullptr);
    checkAll();
    moveByCommand(players[0], reflection, ZoneNames::GRAVE);

    Server_Card *contamination = onTable("Contamination");
    ASSERT_NE(contamination, nullptr);
    checkAll();
    moveByCommand(players[0], contamination, ZoneNames::GRAVE);

    ASSERT_NE(onTable("Null Rod"), nullptr);
    EXPECT_EQ(only(cards[6]).refusal(), ServerInfo_CardMana::OTHER);
    checkAll();
}

TEST_F(CardManaSummaryForgeTest, DerangedAssistantDoesNotTellTheTopCardToAnafenza)
{
    Server_Card *assistant = onTable("Deranged Assistant");
    ASSERT_NE(assistant, nullptr);
    ASSERT_NE(onTable("Anafenza, the Foremost", 1), nullptr);
    stackTop("Test Grove");
    const ServerInfo_CardMana land = shownMana(assistant);
    EXPECT_EQ(only(assistant).produces(), "C");
    const int told = uis[1]->entries.value(keyOf(assistant));
    stackTop("Test Bear");
    EXPECT_EQ(shownMana(assistant).SerializeAsString(), land.SerializeAsString());
    EXPECT_EQ(uis[1]->entries.value(keyOf(assistant)), told);
    expectTheTapRefuses(assistant);
}

class CardManaSummaryManualTest : public CardManaSummaryTest
{
protected:
    CardManaSummaryManualTest()
    {
        automate = false;
    }
};

TEST_F(CardManaSummaryManualTest, AGameWithoutAutomationSaysNothing)
{
    Server_Card *grove = put(players[0], "Test Grove", ZoneNames::TABLE);
    ASSERT_NE(grove, nullptr);
    game->turn().setActivePlayer(1);
    for (auto *ui : uis) {
        EXPECT_TRUE(ui->shown.isEmpty());
        EXPECT_TRUE(ui->entries.isEmpty());
    }
    ServerInfo_Zone info;
    zone(players[0], ZoneNames::TABLE)->getInfo(&info, players[0], false);
    ASSERT_EQ(info.card_list_size(), 1);
    EXPECT_FALSE(info.card_list(0).has_mana());
}

} // namespace
