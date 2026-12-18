"""Parse one supervisor usage record, not arbitrary guest logs."""
import re

_PATTERN = re.compile(
    r"nova-usage user_us=([0-9]{1,20}) system_us=([0-9]{1,20}) "
    r"peak_rss_kib=([0-9]{1,20}) timed_out=([01]) elapsed_us=([0-9]{1,20})"
)

def parse_usage(line: str) -> dict:
    match = _PATTERN.fullmatch(line.removesuffix("\n"))
    if not match:
        raise ValueError("Invalid usage record")
    values = [int(x) for x in match.groups()]
    if any(x > 2**64 - 1 for x in values):
        raise ValueError("Usage counter overflow")
    return dict(zip(("user_us", "system_us", "peak_rss_kib", "timed_out", "elapsed_us"), values))

if __name__ == "__main__":
    import unittest
    class UsageTests(unittest.TestCase):
        def test_valid(self):
            self.assertEqual(parse_usage("nova-usage user_us=1 system_us=2 peak_rss_kib=3 timed_out=0 elapsed_us=4")["elapsed_us"], 4)
        def test_overflow_and_multiple_records(self):
            record="nova-usage user_us=1 system_us=2 peak_rss_kib=3 timed_out=0 elapsed_us=4"
            self.assertEqual(parse_usage(record+"\n")["user_us"],1)
            for line in (record+"\n\n",record.replace("user_us=1","user_us=18446744073709551616")):
                with self.assertRaises(ValueError):
                    parse_usage(line)
        def test_invalid(self):
            for line in ("", "nova-usage user_us=-1", "nova-usage user_us=1 system_us=2 peak_rss_kib=3 timed_out=2 elapsed_us=4"):
                with self.assertRaises(ValueError):
                    parse_usage(line)
    unittest.main()
