import unittest

from simulator.selection import select_gateway


class GatewaySelectionTests(unittest.TestCase):
    def test_no_path(self):
        self.assertIsNone(select_gateway("leaf", {}, "old"))

    def test_clear_winner(self):
        self.assertEqual(select_gateway("leaf", {"west": -88, "east": -70}), "east")

    def test_hold_failover_and_return(self):
        both = {"west": -90, "east": -65}
        active = select_gateway("leaf", both, "west")
        self.assertEqual(active, "west")
        active = select_gateway("leaf", {"east": -65}, active)
        self.assertEqual(active, "east")
        self.assertEqual(select_gateway("leaf", {"west": -40, "east": -65}, active), "east")

    def test_inclusive_band_and_order(self):
        pair = {"north": -60, "south": -63}
        reverse = {"south": -63, "north": -60, "far": -64}
        winners = set()
        for i in range(20):
            node = f"leaf-{i}"
            pick = select_gateway(node, pair)
            self.assertEqual(select_gateway(node, reverse), pick)
            winners.add(pick)
        self.assertEqual(winners, set(pair))

    def test_zero_tolerance(self):
        self.assertEqual(select_gateway("leaf", {"a": -42, "b": -43}, tolerance_db=0), "a")

    def test_bad_input(self):
        for args in [("", {}), ("leaf", {"": -50}), ("leaf", {"a": True}), ("leaf", {}, None, -1)]:
            with self.subTest(args=args), self.assertRaises(ValueError):
                select_gateway(*args)
