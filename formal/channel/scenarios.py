"""Each string is an actor. Its next command waits for local dispatch to return."""
from dataclasses import dataclass


@dataclass(frozen=True)
class Script:
    capacity: int
    actors: tuple
    required: tuple
    target: str = ""
    reenter: tuple = ()       # one receiver enters close or stop before returning
    fail: str = ""            # one named async send fails on buffer insertion


# Preload two messages, queue two more, then read and inspect the remainder.
_RESIDENT = "P1 P2 S3 S4 R1 G2 G3 G4"

SCENARIOS = {
    "rendezvous": Script(0, ("S1", "R1"), ("send.direct", "recv.direct")),
    "writers": Script(0, ("S1 S2 R1 R2",), ("send.queue", "recv.direct")),
    "readers": Script(0, ("R1 R2 S1 S2",), ("recv.queue", "send.direct")),
    "compete": Script(0, ("S1", "S2", "R1", "R2", "cancel", "close"),
                      ("close.writers", "close.readers", "close.after_match", "cancel.tail",
                       "cancel.head", "cancel.committed"), target="S2"),
    "cancel_send": Script(0, ("S1", "R1", "cancel", "close"),
                          ("cancel.before_start", "cancel.before_queue", "cancel.recheck",
                           "cancel.unlinked", "cancel.committed", "cancel.after_return"), target="S1"),
    "cancel_recv": Script(0, ("S1", "R1", "cancel", "stop"),
                          ("cancel.before_start", "cancel.before_queue", "cancel.recheck",
                           "recv.signal_with_writer", "cancel.unlinked", "cancel.committed", "cancel.after_return"), target="R1"),
    "unlink_tail": Script(0, ("S1 S2 cancel S3 R1 R2",), ("cancel.tail",), target="S2"),
    "unlink_middle": Script(0, ("R1 R2 R3 cancel S1 S2",), ("cancel.middle",), target="R2"),
    "unlink_head": Script(0, ("R1 R2 cancel R3 S1 S2",), ("cancel.head",), target="R1"),
    "buffered": Script(1, ("S1 S2 R1 R2",), ("send.buffer", "promote", "recv.buffer")),
    "drain": Script(1, ("S1 S2 close R1 R2 S3",), ("close.writers", "recv.after_close", "send.closed")),
    "discard": Script(1, ("S1 S2 stop R1 P1",), ("stop.discard", "try.retained")),
    "close_resident": Script(2, (_RESIDENT, "cancel"),
                             ("nested.close", "close.pending_tail", "cancel.committed",
                              "cancel.unlinked", "recv.after_close"), target="S3", reenter=("R1", "close")),
    "stop_resident": Script(2, (_RESIDENT, "cancel"),
                            ("nested.stop", "stop.pending_tail", "cancel.committed",
                             "cancel.unlinked", "stop.discard"), target="S3", reenter=("R1", "stop")),
    "race_resident": Script(2, (_RESIDENT, "close", "stop"),
                            ("close.pending_tail", "stop.pending_tail", "recv.after_close", "stop.discard")),
    "shutdown": Script(1, ("S1 S2", "close stop", "R1"), ("recv.after_close", "stop.discard")),
    "race_stop": Script(1, ("S1", "S2", "R1", "close", "stop"),
                        ("promote", "stop.after_match", "stop.readers", "stop.writers", "stop.discard")),
    "race_promotion": Script(1, ("S1 S2", "R1 R2", "cancel", "stop"),
                             ("promote", "cancel.unlinked", "cancel.committed"), target="S2"),
    "race_read": Script(1, ("S1", "R1", "cancel", "close"),
                        ("recv.signal_with_buffer", "cancel.unlinked", "recv.after_close"), target="R1"),
    "buffer_error": Script(1, ("S1 S2 R1",), ("send.buffer.error",), fail="S1"),
    "promote_error": Script(1, ("S1 S2 R1 R2 close",), ("promote.error",), fail="S2"),
    "gap": Script(1, ("S1 S2 S3 R1 P1 S4 G1 R2",),
                  ("promote.error", "send.waiting_precedes_space", "try.retained", "try.from_send"), fail="S2"),
    "try_pair": Script(0, ("P1 G1 R1 P2 S1 G2",), ("try.retained", "try.empty", "try.to_recv", "try.from_send")),
    "try_buffer": Script(1, ("P1 P2 S1 G1 close G2 P3",), ("try.retained", "promote", "try.buffer")),
    "close_nested": Script(0, ("S1 S2 R1",), ("nested.close", "close.writers"), reenter=("R1", "close")),
    "stop_nested": Script(1, ("S1 S2 R1",), ("nested.stop", "promote", "stop.discard"), reenter=("R1", "stop")),
}

QUICK = ("rendezvous", "cancel_send", "unlink_middle", "unlink_tail", "drain",
         "stop_nested", "try_pair", "close_resident")
