#!/bin/sh
# A stand-in for the pi CLI: prints its recorded transcript (tests/agent/transcripts), ignores the arguments.
cat "$(dirname "$0")/../transcripts/pi.jsonl"
