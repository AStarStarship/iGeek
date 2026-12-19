#!/usr/bin/env python3
# Copyright AStarship <https://astarship.net>.
"""TerminalWorld <-> remote policy terminal agent.

Links the iGeek TerminalWorld environment (terminal_engine.py) to a
chat-completions endpoint that serves a policy checkpoint. The agent observes
the terminal screen, asks the model for the next shell command, and executes it
in the simulated terminal — one full episode of the loop.

The served checkpoint may keep training; its command quality is bounded by the
checkpoint, not by this bridge. The bridge is the deliverable:

    environment -> prompt -> policy server -> parse -> action -> step -> repeat

Wire contract (stdlib only, no external deps):

    POST $IGEEK_POLICY_URL   (OpenAI-compatible chat completions)

Usage:

    export IGEEK_POLICY_URL=http://<host>:<port>/v1/chat/completions
    export IGEEK_POLICY_MODEL=<checkpoint-name>
    python3 terminal_agent.py [--model NAME] [--task "..."] [--max-steps N]

Endpoint and checkpoint name are deployment-specific and are read from the
environment; no host, port or checkpoint name is baked into this file.
"""

import argparse
import json
import os
import re
import sys
import urllib.request

from terminal_engine import TerminalWorld, TermActionChars, COMMAND_MAP

POLICY_URL_ENV = 'IGEEK_POLICY_URL'
POLICY_MODEL_ENV = 'IGEEK_POLICY_MODEL'

# Command vocabulary -> action index. TermActionChars = (p, l, e, c, k, x)
# -> pwd, ls, echo, cd, clear, exit; world.step(idx) uses that order.
_COMMAND_TO_IDX = {name: TermActionChars.index(char)
                   for char, name in COMMAND_MAP.items()}
# Also accept the single-char codes themselves (lenient parsing).
for char in COMMAND_MAP:
  _COMMAND_TO_IDX[char] = TermActionChars.index(char)

DEFAULT_ACTION = 'pwd'

_SYSTEM = ("You are a Linux terminal agent. Respond with exactly one shell "
           "command word, chosen from: pwd, ls, echo, cd, clear, exit. "
           "Output only that single word and nothing else.")


def AskRemotePolicy(messages, model=None, max_tokens=24, temperature=0.0):
  """One chat-completions call to the policy server. Returns the assistant text.

  The endpoint comes from $IGEEK_POLICY_URL and the served checkpoint from
  $IGEEK_POLICY_MODEL (or the model argument). Nothing is defaulted to an
  internal address, so a missing setting fails loudly instead of silently
  reaching a host.
  """
  url = os.environ.get(POLICY_URL_ENV, '').strip()
  if not url:
    raise SystemExit('%s is not set (OpenAI-compatible chat-completions URL)'
                     % POLICY_URL_ENV)
  model = (model or os.environ.get(POLICY_MODEL_ENV, '')).strip()
  if not model:
    raise SystemExit('%s is not set (checkpoint name served by the policy '
                     'server)' % POLICY_MODEL_ENV)
  body = json.dumps({
      'model': model,
      'messages': messages,
      'max_tokens': max_tokens,
      'temperature': temperature,
  }).encode('utf-8')
  req = urllib.request.Request(
      url, data=body, headers={'Content-Type': 'application/json'})
  with urllib.request.urlopen(req, timeout=60) as resp:
    payload = json.loads(resp.read().decode('utf-8'))
  return payload['choices'][0]['message']['content']


def ParseCommand(text):
  """Map the model's free text to one action index (lenient fallback)."""
  if not text:
    return _COMMAND_TO_IDX[DEFAULT_ACTION]
  for word in re.findall(r'[a-z]+', text.lower()):
    if word in _COMMAND_TO_IDX:
      return _COMMAND_TO_IDX[word]
  return _COMMAND_TO_IDX[DEFAULT_ACTION]


def RunEpisode(task, model=None, max_steps=20, verbose=True):
  """One agent episode: observe -> model -> parse -> step -> repeat."""
  world = TerminalWorld()
  world.reset()
  trajectory = []
  total_reward = 0.0
  for step in range(max_steps):
    obs = world.to_dict()['observation']
    if obs.get('done'):
      break
    user = ("Task: %s\nTerminal screen:\n%s\nCurrent directory: %s\n"
            "Next command:" % (task, obs['screen'], obs['cwd']))
    raw = AskRemotePolicy(
        [{'role': 'system', 'content': _SYSTEM},
         {'role': 'user', 'content': user}],
        model=model)
    idx = ParseCommand(raw)
    cmd_name = COMMAND_MAP[TermActionChars[idx]]
    result = world.step(idx)
    reward = result['reward']
    total_reward += reward
    trajectory.append({
        'step': step + 1,
        'model_output': (raw or '').strip(),
        'action': cmd_name,
        'reward': reward,
        'terminal': result['terminal'],
    })
    if verbose:
      print("[%02d] model> %r  ->  %s  (reward %+.2f)"
            % (step + 1, (raw or '').strip(), cmd_name, reward))
    if result['terminal']:
      break
  if verbose:
    print("\nEpisode done: %d steps, total reward %+.2f (model=%s)"
          % (len(trajectory), total_reward,
             model or os.environ.get(POLICY_MODEL_ENV, '')))
  return trajectory, total_reward


def main(argv):
  ap = argparse.ArgumentParser(description=__doc__)
  ap.add_argument('--model', default=None,
                  help='checkpoint name (default: $%s)' % POLICY_MODEL_ENV)
  ap.add_argument('--task',
                  default='Explore the terminal, list the directory, then exit.')
  ap.add_argument('--max-steps', type=int, default=20)
  args = ap.parse_args(argv)
  RunEpisode(args.task, model=args.model, max_steps=args.max_steps)


if __name__ == '__main__':
  main(sys.argv[1:])
