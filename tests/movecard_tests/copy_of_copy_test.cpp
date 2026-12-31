/** @file copy_of_copy_test.cpp
 *  @brief #4690: the exceptions of a copy of a copy apply on top of the copied ones (CR 707.2, 707.9b): what the first
 *         copy added goes when the second replaces it. Tokens, permanents that are copies for a turn, undo, snapshots.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/game_state_snapshot.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_sba.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

using gamestate::GameStateSnapshot;

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    // The abilities are the ones of the real cards, as a spell each.
    // Ratadrabik of Urborg: not legendary, a 2/2 black Zombie in addition.
    {"raise", "Name:Test Raise\nManaCost:1 B\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
              "NonLegendary$ True | SetPower$ 2 | SetToughness$ 2 | AddTypes$ Zombie | AddColors$ Black\n"},
    // Croaking Counterpart: a 1/1 green Frog.
    {"croak", "Name:Test Croak\nManaCost:1 G U\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
              "SetPower$ 1 | SetToughness$ 1 | SetColor$ Green | SetCreatureTypes$ Frog\n"},
    // The Eleventh Hour: a legendary Alien named Prisoner Zero.
    {"hour", "Name:Test Hour\nManaCost:3 U\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
             "NewName$ Prisoner Zero | SetCreatureTypes$ Alien | AddTypes$ Legendary\n"},
    {"quick", "Name:Test Quick\nManaCost:1 R\nTypes:Sorcery\nA:SP$ CopyPermanent | ValidTgts$ Creature | "
              "AddKeywords$ Haste | AddTypes$ Artifact\n"},
    // Each other creature becomes a copy until end of turn, not legendary.
    {"mirror", "Name:Test Mirror\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Clone | Defined$ Targeted | "
               "CloneTarget$ Valid Creature.NotDefinedTargeted | NonLegendary$ True | Duration$ UntilEndOfTurn | "
               "ValidTgts$ Creature\n"},
    {"hero", "Name:Test Hero\nManaCost:2 W\nTypes:Legendary Creature Human\nPT:3/3\nK:Flying\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

const char *kToken = "Name:Test Saproling Token\nManaCost:no cost\nColors:green\nTypes:Creature Saproling\nPT:1/1\n"
                     "Oracle:\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Raise", "Test Croak", "Test Hour", "Test Quick", "Test Mirror", "Test Hero", "Test Bear"}) {
        deck.addCard(name, "main");
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopyOfCopyTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript("g_1_1_test_saproling", kToken);
        for (int i = 0; i < 2; ++i) {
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
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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

    QStringList colorsOf(const Server_Card *card) const
    {
        return serverrules::factsOf(server.library, card, true).colors;
    }

    QStringList typesOf(const Server_Card *card) const
    {
        return serverrules::factsOf(server.library, card, true).types;
    }

    static QList<Server_Card *> table(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::TABLE)->getCards();
    }

    /// Resolves @p spellName of player A, aimed at @p target.
    void cast(const QString &spellName, const Server_Card *target)
    {
        Server_Card *spell = put(players[0], spellName, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        ASSERT_EQ(arrow(players[0], spell, target), Response::RespOk);
        GameEventStorage ges;
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
        recompute();
    }

    /// What the server does after each command: it writes the P/T that the board gives now.
    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }

    /// The token @p spellName makes of @p target.
    Server_Card *copyWith(const QString &spellName, const Server_Card *target)
    {
        const QList<Server_Card *> before = table(players[0]);
        cast(spellName, target);
        for (Server_Card *card : table(players[0])) {
            if (!before.contains(card)) {
                return card;
            }
        }
        ADD_FAILURE() << "no copy by " << spellName.toStdString();
        return nullptr;
    }

    void undo()
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        Command_UndoResolve cmd;
        ASSERT_EQ(players[0]->cmdUndoResolve(cmd, rc, ges), Response::RespOk);
        recompute();
    }

    /// Types, colours and P/T, in one line that names what differs.
    std::string look(const Server_Card *card) const
    {
        QStringList types = typesOf(card);
        QStringList colors = colorsOf(card);
        types.sort();
        colors.sort();
        return QStringLiteral("%1 | %2 | %3").arg(types.join(' '), colors.join(' '), card->getPT()).toStdString();
    }
};

TEST_F(CopyOfCopyTest, SetColourAndCreatureTypesReplaceWhatTheFirstCopyAdded)
{
    startGame();
    Server_Card *hero = put(players[0], "Test Hero", ZoneNames::TABLE);
    Server_Card *zombie = copyWith("Test Raise", hero);
    ASSERT_NE(zombie, nullptr);
    EXPECT_EQ(look(zombie), "Creature Human Zombie | Black White | 2/2");
    Server_Card *frog = copyWith("Test Croak", zombie);
    ASSERT_NE(frog, nullptr);
    // Green only, a Frog and no Zombie. Still not legendary: that exception was copied and nothing replaced it.
    EXPECT_EQ(look(frog), "Creature Frog | Green | 1/1");
    const QString note = frog->getAnnotation();
    EXPECT_TRUE(note.contains("Frog") && note.contains("not legendary")) << note.toStdString();
    EXPECT_FALSE(note.contains("Zombie") || note.contains("Black")) << note.toStdString();
    EXPECT_EQ(look(zombie), "Creature Human Zombie | Black White | 2/2");
    undo();
    EXPECT_EQ(table(players[0]).size(), 2);
    EXPECT_EQ(look(zombie), "Creature Human Zombie | Black White | 2/2");
}

TEST_F(CopyOfCopyTest, AnAddedLegendaryComesBackAfterNotLegendary)
{
    startGame();
    Server_Card *hero = put(players[0], "Test Hero", ZoneNames::TABLE);
    Server_Card *zombie = copyWith("Test Raise", hero);
    ASSERT_NE(zombie, nullptr);
    Server_Card *alien = copyWith("Test Hour", zombie);
    ASSERT_NE(alien, nullptr);
    EXPECT_EQ(look(alien), "Alien Creature Legendary | Black White | 2/2");
    EXPECT_EQ(serverrules::nameInEffect(server.library, alien), QString("Prisoner Zero"));
    EXPECT_FALSE(alien->getAnnotation().contains("not legendary")) << alien->getAnnotation().toStdString();
    // And the other way round: a copy of the legendary Alien that isn't legendary keeps its name.
    Server_Card *again = copyWith("Test Raise", alien);
    ASSERT_NE(again, nullptr);
    EXPECT_EQ(look(again), "Alien Creature Zombie | Black White | 2/2");
    EXPECT_EQ(serverrules::nameInEffect(server.library, again), QString("Prisoner Zero"));
    undo();
    undo();
    EXPECT_EQ(table(players[0]).size(), 2);
}

TEST_F(CopyOfCopyTest, TheLegendRuleReadsTheLastCopysAnswer)
{
    startGame();
    Server_Card *hero = put(players[0], "Test Hero", ZoneNames::TABLE);
    Server_Card *zombie = copyWith("Test Raise", hero);
    ASSERT_NE(zombie, nullptr);
    Server_Card *first = copyWith("Test Hour", zombie);
    ASSERT_NE(first, nullptr);
    const auto legendRule = [&] {
        for (const SbaFinding &finding : computeAdvisorySbas(game, server.library)) {
            if (finding.kind == SbaFinding::LegendRule) {
                return true;
            }
        }
        return false;
    };
    EXPECT_FALSE(legendRule());
    ASSERT_NE(copyWith("Test Hour", zombie), nullptr);
    EXPECT_TRUE(legendRule()) << "two legendary permanents named Prisoner Zero";
}

TEST_F(CopyOfCopyTest, AbilitiesAndTypesThatAreOnlyAddedAddUp)
{
    startGame();
    Server_Card *hero = put(players[0], "Test Hero", ZoneNames::TABLE);
    Server_Card *zombie = copyWith("Test Raise", hero);
    ASSERT_NE(zombie, nullptr);
    Server_Card *quick = copyWith("Test Quick", zombie);
    ASSERT_NE(quick, nullptr);
    EXPECT_EQ(look(quick), "Artifact Creature Human Zombie | Black White | 2/2");
    Server_Card *frog = copyWith("Test Croak", quick);
    ASSERT_NE(frog, nullptr);
    EXPECT_EQ(look(frog), "Artifact Creature Frog | Green | 1/1");
    const QStringList keywords = serverrules::factsOf(server.library, frog, true).keywords;
    EXPECT_TRUE(keywords.contains("Haste") && keywords.contains("Flying")) << keywords.join(',').toStdString();
}

TEST_F(CopyOfCopyTest, ACopiedTokenKeepsItsOwnValuesUnderTheExceptions)
{
    startGame();
    GameEventStorage ges;
    Server_Card *saproling =
        players[0]->createTokenCard(players[0]->getZones().value(ZoneNames::TABLE), {"Test Saproling Token", QString()},
                                    0, 0, QString(), true, ges, false, "g", "1/1");
    ASSERT_NE(saproling, nullptr);
    saproling->setTokenScript("g_1_1_test_saproling");
    Server_Card *zombie = copyWith("Test Raise", saproling);
    ASSERT_NE(zombie, nullptr);
    EXPECT_EQ(look(zombie), "Creature Saproling Zombie | Black Green | 2/2");
    Server_Card *alien = copyWith("Test Hour", zombie);
    ASSERT_NE(alien, nullptr);
    EXPECT_EQ(look(alien), "Alien Creature Legendary | Black Green | 2/2");
}

TEST_F(CopyOfCopyTest, ATemporaryCopyOfACopyEndsUndoesAndSurvivesASnapshot)
{
    startGame();
    Server_Card *hero = put(players[0], "Test Hero", ZoneNames::TABLE);
    Server_Card *zombie = copyWith("Test Raise", hero);
    ASSERT_NE(zombie, nullptr);
    Server_Card *alien = copyWith("Test Hour", zombie);
    ASSERT_NE(alien, nullptr);
    Server_Card *frog = copyWith("Test Croak", zombie);
    ASSERT_NE(frog, nullptr);
    const std::string frogBefore = look(frog);
    const CardRulesState::CopyMods modsBefore = frog->getCopyMods();

    // The frog (a copy of a copy itself) becomes a copy of the Alien until end of turn, except it isn't legendary.
    cast("Test Mirror", alien);
    EXPECT_TRUE(frog->isTempCopy());
    EXPECT_EQ(look(frog), "Alien Creature | Black White | 2/2");
    GameStateSnapshot during = GameStateSnapshot::capture(game);
    game->snapshotRegistry().hold(&during, during.referencedCards());

    undo();
    EXPECT_EQ(look(frog), frogBefore);
    EXPECT_EQ(frog->getCopyMods(), modsBefore);
    EXPECT_FALSE(during.sameAs(GameStateSnapshot::capture(game)));
    ASSERT_TRUE(during.restore(game));
    EXPECT_TRUE(during.sameAs(GameStateSnapshot::capture(game)));
    EXPECT_TRUE(frog->isTempCopy());
    EXPECT_EQ(look(frog), "Alien Creature | Black White | 2/2");

    game->nextTurn();
    recompute();
    EXPECT_FALSE(frog->isTempCopy());
    EXPECT_EQ(look(frog), frogBefore);
    EXPECT_EQ(frog->getCopyMods(), modsBefore);
}

// Every pair (and a third on top) of type exceptions: joined, they give what applying one after the other gives.
TEST(CopyExceptionsTable, JoinedExceptionsGiveTheSameTypesAsOneAfterTheOther)
{
    using Mods = CardRulesState::CopyMods;
    QList<Mods> all(1);
    for (const QStringList &add : {QStringList{}, QStringList{"Zombie"}, QStringList{"Artifact"},
                                   QStringList{"Legendary"}, QStringList{"Creature Frog"}, QStringList{"Equipment"}}) {
        for (int bits = 0; bits < 16; ++bits) {
            Mods mods;
            mods.addTypes = add;
            mods.removeCardTypes = bits & 1;
            mods.removeSubTypes = bits & 2;
            mods.setsCreatureTypes = bits & 4;
            if (mods.setsCreatureTypes) {
                mods.creatureTypes = QStringList{"Alien"};
            }
            mods.nonLegendary = bits & 8;
            all.append(mods);
        }
    }
    const QList<QStringList> printed = {{"Legendary", "Creature", "Human"},
                                        {"Artifact", "Creature", "Equipment", "Golem"},
                                        {"Enchantment", "Aura"},
                                        {"Land", "Forest"}};
    const auto sorted = [](QStringList types) {
        types.sort();
        return types.join(QLatin1Char(' '));
    };
    int wrong = 0;
    const auto check = [&](const QStringList &base, const QList<Mods> &copies) {
        QStringList inOrder = base;
        Mods joined;
        for (const Mods &copy : copies) {
            copy.applyToTypes(inOrder);
            joined = joined.withExceptions(copy);
        }
        QStringList atOnce = base;
        joined.applyToTypes(atOnce);
        if (sorted(inOrder) != sorted(atOnce) && ++wrong <= 5) {
            ADD_FAILURE() << sorted(base).toStdString() << ": " << sorted(atOnce).toStdString() << " instead of "
                          << sorted(inOrder).toStdString();
        }
    };
    for (const QStringList &base : printed) {
        for (qsizetype i = 0; i < all.size(); ++i) {
            for (qsizetype j = 0; j < all.size(); ++j) {
                check(base, {all[i], all[j]});
                check(base, {all[i], all[j], all[(i * 7 + j * 3) % all.size()]});
            }
        }
    }
    EXPECT_EQ(wrong, 0);
}

TEST(CopyExceptionsTable, TheOtherExceptionsOfTheSecondCopyReplaceTheirOwnKindOnly)
{
    CardRulesState::CopyMods first;
    first.addColors = QStringList{"Black"};
    first.newName = QStringLiteral("First");
    first.setsPower = first.setsToughness = true;
    first.power = first.toughness = 2;
    first.addKeywords = QStringList{"Haste"};
    CardRulesState::CopyMods second;
    second.setsColor = true; // colourless
    second.setsPower = true;
    second.power = 7;
    const CardRulesState::CopyMods joined = first.withExceptions(second);
    EXPECT_TRUE(joined.setsColor && joined.colors.isEmpty() && joined.addColors.isEmpty());
    EXPECT_EQ(joined.power, 7);
    EXPECT_EQ(joined.toughness, 2);
    EXPECT_EQ(joined.newName, QString("First"));
    EXPECT_EQ(joined.addKeywords, QStringList{"Haste"});
    // The other way round the added colour comes on top of the set one.
    EXPECT_EQ(second.withExceptions(first).addColors, QStringList{"Black"});
    // Nothing new changes nothing.
    EXPECT_EQ(first.withExceptions({}), first);
    EXPECT_EQ(CardRulesState::CopyMods().withExceptions(first), first);
}

} // namespace
