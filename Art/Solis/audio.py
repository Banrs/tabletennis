"""Generate the original Solis court sounds and score, with no external samples.

python3 Art/Solis/audio.py
Requires NumPy. Unreal source files go to Art/Exports/SolisAudio.
"""
from __future__ import annotations

import math
import wave
import zlib
from pathlib import Path

import numpy as np

OUT = Path(__file__).resolve().parents[1] / "Exports" / "SolisAudio"
RATE = 48_000
TAU = 2 * math.pi
BEAT = 0.6
BAR = 4 * BEAT


def generator(key):
    # Changing one effect must leave the other recordings unchanged.
    return np.random.default_rng(zlib.crc32(("Solis-" + key).encode()))


def time(seconds):
    return np.arange(round(seconds * RATE), dtype=np.float64) / RATE


def gain(db):
    return 10 ** (db / 20)


def rms(signal):
    return np.sqrt(np.mean(signal**2))


def fade(signal, attack=0.0001, release=0.02):
    for part, length in ((signal, attack), (signal[::-1], release)):
        count = min(len(signal), round(length * RATE))
        if count:
            part[:count] *= np.sin(np.linspace(0, TAU / 4, count)) ** 2
    return signal


def write(name, signal, peak, level=None):
    signal = signal - np.mean(signal, axis=0)
    scale = gain(peak) / np.max(np.abs(signal))
    if level is not None:
        scale = min(scale, gain(level) / rms(signal))
    data = np.round(signal * scale * 32767)
    if not np.isfinite(data).all() or np.max(np.abs(data)) > 32767 or rms(data) < 1:
        raise ValueError(name)
    if data.ndim == 2 and abs(20 * np.log10(rms(data[:, 0]) / rms(data[:, 1]))) > 1.5:
        raise ValueError(f"{name} has more than 1.5 dB of channel imbalance")
    with wave.open(str(OUT / f"{name}.wav"), "wb") as audio:
        audio.setparams((1 if data.ndim == 1 else data.shape[1], 2, RATE, len(signal), "NONE", ""))
        audio.writeframes(data.astype("<i2").tobytes())


def noise(rng, t, low, high):
    # A periodic, smoothly band-limited noise bed. Suitable for seamless loops.
    hz = np.fft.rfftfreq(len(t), 1 / RATE)
    band = (1 - np.exp(-(hz / low) ** 2)) / (1 + (hz / high) ** 4)
    phase = rng.uniform(0, TAU, len(hz))
    out = np.fft.irfft(band * np.exp(1j * phase), n=len(t))
    return out / rms(out)


def mode(t, hz, decay, shift=0, phase=0):
    return np.sin(TAU * (hz * t + shift * (1 - np.exp(-t / 0.003))) + phase) * np.exp(-t / decay)


def early(signal):
    """First reflections off the table, deck and distant windbreaks."""
    result = signal.copy()
    for delay, ratio in ((0.0041, -0.11), (0.0109, 0.085), (0.0237, 0.084), (0.038, -0.044), (0.056, 0.027)):
        d = round(delay * RATE)
        result[d:] += signal[:-d] * ratio
    return fade(result)


def impact(name, power, index, level):
    rng = generator(f"{name}-{index}")
    t = time(0.235)
    detune = rng.uniform(0.977, 1.023)
    attack = noise(rng, t, 650, 4850)
    snap = noise(rng, t, 8000, 11400)
    ring = np.zeros(len(t))
    if name == "paddle_brush":
        # A separate skim over the rubber. The blade underneath it still
        # comes from the soft, medium or hard set at the same instant.
        grain = noise(rng, t, 1650, 5530)
        decay = rng.uniform(.0063, .0092)
        envelope = (1. - np.exp(-t / .00054)) * np.exp(-t / decay)
        ring += .61 * grain * envelope
        ring += .11 * snap * np.exp(-t / .0024)
        ring += .12 * mode(t, 2110 * detune, .004, .13)
    elif name.startswith("paddle"):
        # Two dominant damped blade modes and a brief shell transient.
        # Frequencies are a voicing choice, not a model of one commercial blade.
        for hz, volume, decay in ((249, .28, .013), (803, .94, .012), (1273, .72, .009), (3027, .18, .004)):
            ring += volume * rng.uniform(.82, 1.1) * mode(t, hz * detune, decay * (.70 + .53 * power), .038)
        ring += attack * (.14 + .12 * power) * np.exp(-t / .0028)
        ring += snap * (.04 + .28 * power ** 2) * np.exp(-t / .0018)
    elif name == "table":
        for hz, volume, decay in ((181,.59,.024), (332,.4,.016), (582,.31,.012),
                                  (1422,.45,.013), (2137,.85,.009), (3340,.46,.006)):
            ring += volume * mode(t, hz * detune, decay, .016, rng.uniform(0, .5))
        ring += (attack * .19 + snap * .16) * np.exp(-t / .0023)
    elif name == "floor":
        ring = .54 * mode(t, 142 * detune, .024) + mode(t, 409 * detune, .012)
        ring += .33 * mode(t, 1277 * detune, .006) + .32 * attack * np.exp(-t / .003)
    elif name == "net":
        ring = mode(t, 294 * detune, .025, .5) + .37 * mode(t, 723 * detune, .009)
        ring += attack * .45 * np.exp(-t / .009)
    else:
        raise ValueError(name)
    write(f"{name}_{index}", early(np.tanh(ring * (.65 + .31 * power))), level)


def movement(name, i, peak):
    rng = generator(f"{name}-{i}")
    t = time(.29)
    pitch = rng.uniform(.86, 1.14)
    if name == "step":
        shoe = noise(rng, t, 70, 420)
        grit = noise(rng, t, 1150, 3850)
        sound = (mode(t, 124 * pitch, .029, .23) + .48 * shoe * np.exp(-t / .023))
        sound += .085 * grit * (np.exp(-t / .035) + np.exp(-((t - .043) / .024)**2))
    elif name == "squeak":
        squeal = TAU * (t * 760 * pitch + .36 * np.sin(66 * t) + np.sin(28 * t) * 3)
        sound = (np.sin(squeal) + .25 * np.sin(2*squeal) + .23 * noise(rng, t, 1030, 3180))
        sound *= np.exp(-((t - .043) / .026)**2) * (.67 + .33 * np.sin(116 * t))
    elif name == "swish":
        sound = noise(rng, t, 270, 1320) * np.exp(-((t - .048) / .042) ** 2)
        sound += .3 * noise(rng, t, 1740, 5100) * np.exp(-((t - .039) / .026) ** 2)
    else:
        raise ValueError(name)
    write(f"{name}_{i}", early(fade(sound, .007)), peak)


def pan(x, side):
    # Equal power across the full quarter circle. Zero is dead centre.
    angle = (side + 1) * TAU / 8
    return x[:, None] * np.array([np.cos(angle), np.sin(angle)])[None, :]


def coast():
    # All modulation frequencies are integer cycles per loop. No fades at the seam.
    for name, duration, peak, level in (("sea", 23., -19, -34), ("breeze", 17., -26, -42)):
        rng = generator(name)
        t = time(duration)
        cycle = t * TAU / duration
        sound = np.zeros((len(t), 2))
        if name == "sea":
            for i, side in enumerate((-.84, .06, .88)):
                crest = (.5 + .5 * np.cos(3 * cycle + i * 1.9 + .8 * np.sin(cycle + i)))**2
                foam = noise(rng, t, 540, 3470) + .33 * noise(rng, t, 2600, 8800)
                wavelet = noise(rng, t, 95, 780) * (.31 + .46 * np.roll(crest, -12300))
                wavelet += foam * (.09 + .78 * crest) * (1 + .13 * np.cos(32 * cycle + 2 * i))
                sound += pan(wavelet, side)
        else:
            for i, side in enumerate((-.78, .78)):
                air = noise(rng, t, 120, 425) * .53 + noise(rng, t, 1360, 6800) * .32
                gust = (.5 + .5 * np.sin(2 * cycle + i * 2.1 + .45 * np.sin(8 * cycle))) ** 3
                sound += pan(air * (.21 + gust) * (1 + .08 * np.sin(73 * cycle + i)), side)
        write(name + "_loop", sound, peak, level)
    for i in range(1, 4):
        rng = generator(f"bird{i}")
        t = time(1.25)
        sound = np.zeros(len(t))
        for start, length in ((0., .37), (.38, .25), (.78, .15)):
            n = round(start * RATE)
            x = time(length)
            pitch = rng.uniform(1360, 1730)
            tone = TAU * pitch * (x + .016*np.sin(12*x) + .00036*np.sin(122*x))
            voice = (np.sin(tone) + .21 * np.sin(tone * 2)) * np.sin(math.pi * x / length)**3
            sound[n:n+len(x)] += voice * (.9 - start * .57)
        write(f"gull_{i}", sound, -27)

def hands(rng, seconds, people, rate, shape):
    """A crowd of pairs of hands, each with its own pitch, place and tempo. Shape is how many are clapping over time, 0 to 1."""
    t = time(seconds)
    out = np.zeros((len(t), 2))
    short = time(.055)
    for person in range(people):
        pitch, side = rng.uniform(780, 1750), rng.uniform(-.92, .92)
        far = rng.uniform(.35, 1.)
        body = noise(rng, short, pitch * .62, pitch * 1.5)
        clap = fade((body + .45 * mode(short, pitch, .006)) * np.exp(-short / rng.uniform(.006, .013)), .0004, .01)
        join, tempo = rng.uniform(0., 1.), rate * rng.uniform(.84, 1.19)
        at = rng.uniform(0., 1. / tempo)
        while at < seconds - .06:
            level = shape(at / seconds)
            if level > join * .92:
                stamp(out, at, clap, far * rng.uniform(.72, 1.), side)
            at += rng.normal(1. / tempo, .011)
    return out


def shout(rng, seconds, start, high, end, vowel, soft=.0):
    """One voice on one vowel. A pulse train through three resonances, with breath and a natural wobble."""
    t = time(seconds)
    x = t / seconds
    glide = np.interp(x, (0., .28, .72, 1.), (start, high, high * .97, end))
    wobble = 1. + .013 * np.sin(TAU * rng.uniform(4.6, 6.4) * t + rng.uniform(0, TAU)) * np.clip(x * 3, 0, 1)
    phase = TAU * np.cumsum(glide * wobble) / RATE
    source = sum(np.sin(phase * k) / k ** 1.25 for k in range(1, 17))
    source = source * (1. - .5 * soft) + noise(rng, t, 700, 5200) * (.12 + .5 * soft)
    spectrum = np.fft.rfft(source)
    hz = np.fft.rfftfreq(len(t), 1 / RATE)
    size = rng.uniform(.93, 1.14)
    gate = sum(level / (1. + ((hz - centre * size) / width) ** 2) for centre, width, level in vowel)
    voice = np.fft.irfft(spectrum * (gate + .012), n=len(t))
    rise, fall = rng.uniform(.05, .14), rng.uniform(.28, .5)
    return voice / rms(voice) * np.minimum(1., t / rise) * np.minimum(1., (seconds - t) / (fall * seconds)) ** 1.4


def even(signal):
    """People sit where they like, but the crowd as a whole is in the middle."""
    return signal / np.sqrt(np.mean(signal**2, axis=0)) * rms(signal)


OO = ((340, 70, 1.), (870, 110, .42), (2300, 190, .06))
AY = ((560, 90, 1.), (1750, 150, .50), (2520, 210, .22))
OH = ((520, 90, 1.), (920, 120, .60), (2480, 220, .07))


def guests():
    for i in range(1, 4):
        rng = generator(f"crowd-clap-{i}")
        swell = lambda x: np.interp(x, (0., .07, .40, 1.), (.25, .85, .62, 0.))
        write(f"crowd_clap_{i}", even(hands(rng, 2.1, 26, 4.5, swell)), -13, -31)
    for i in range(1, 4):
        rng = generator(f"crowd-cheer-{i}")
        swell = lambda x: np.interp(x, (0., .06, .55, 1.), (.3, 1., .8, 0.))
        out = hands(rng, 3.1, 44, 5.1, swell)
        out *= .9 / rms(out)
        voices = np.zeros_like(out)
        for person in range(24):
            low = rng.random() < .5
            base = rng.uniform(125, 185) if low else rng.uniform(235, 345)
            woo = rng.random() < .62
            length = rng.uniform(.75, 1.75)
            sound = shout(rng, length, base * 1.05, base * (1.75 if woo else 1.38), base * (1.2 if woo else 1.05), OO if woo else AY)
            stamp(voices, .03 + rng.uniform(0., .42) + (.9 if person % 6 == 0 else 0.), sound, rng.uniform(.35, 1.), rng.uniform(-.88, .88))
        write(f"crowd_cheer_{i}", even(out + voices * .8 / rms(voices)), -9, -26)
    for i in range(1, 4):
        rng = generator(f"crowd-gasp-{i}")
        out = np.zeros((round(1.5 * RATE), 2))
        for person in range(20):
            base = rng.uniform(120, 175) if rng.random() < .5 else rng.uniform(215, 300)
            sound = shout(rng, rng.uniform(.55, .95), base * 1.02, base * 1.28, base * .86, OH, .35)
            stamp(out, .02 + rng.uniform(0., .13), sound, rng.uniform(.4, 1.), rng.uniform(-.88, .88))
        write(f"crowd_gasp_{i}", even(out), -14, -30)
    # Talk around the court, too far off to make out a word. Loops without a seam.
    rng = generator("crowd-talk")
    duration = 19.
    out = np.zeros((round(duration * RATE), 2))
    for person in range(15):
        side, base = rng.uniform(-.9, .9), rng.uniform(105, 165) if rng.random() < .5 else rng.uniform(180, 255)
        at = rng.uniform(0., 3.)
        while at < duration - 1.:
            for syllable in range(rng.integers(3, 11)):
                length = rng.uniform(.10, .24)
                pitch = base * rng.uniform(.88, 1.22)
                vowel = (OO, AY, OH)[rng.integers(3)]
                stamp(out, at, shout(rng, length, pitch, pitch * 1.05, pitch * .92, vowel, .2), rng.uniform(.4, 1.), side)
                at += length * rng.uniform(.78, 1.05)
            at += rng.uniform(.7, 3.6)
    write("crowd_loop", even(out), -20, -40)


def voice(pitch, sustain=.32, kind="mallet"):
    t = time(sustain + .38)
    hz = 440 * 2**((pitch - 69)/12)
    angle = TAU * hz * t
    if kind == "mallet":
        # A soft wooden attack and two octave partials.
        x = np.sin(angle + 1.3 * np.exp(-t / .012) * np.sin(2.01 * angle))
        x += .26 * np.sin(angle * 3.97) * np.exp(-t / .065)
        x += .065 * np.sin(angle * 7.17) * np.exp(-t / .04)
        x *= np.exp(-t / (sustain * .52))
        attack = .002
    elif kind == "keys":
        x = .54 * np.sin(angle * 1.002) + .46 * np.sin(angle * .998)
        x += .28 * np.sin(2 * angle + 1.06 * np.sin(angle) * np.exp(-t / .08)) * np.exp(-t / .22)
        x *= np.exp(-t / sustain)
        attack = .009
    elif kind == "pluck":
        x = np.sin(angle + .66 * np.sin(3 * angle) * np.exp(-t / .043))
        x += .38 * np.sin(2 * angle) * np.exp(-t / .17) + .22 * np.sin(3 * angle) * np.exp(-t / .1)
        x *= np.exp(-t / (sustain * .74))
        attack = .004
    elif kind == "bass":
        x = .84 * np.sin(angle) + .37 * np.sin(2 * angle) + .12 * np.sin(3 * angle)
        x *= np.exp(-t / (sustain * 1.32))
        attack = .012
    else:
        raise ValueError(kind)
    x *= np.exp(-np.maximum(0., t - sustain) / .087)
    return fade(x, attack, .09)


def stamp(out, offset, signal, volume=1., side=0.):
    start = round(offset * RATE) % len(out)
    if out.ndim == 2:
        signal = pan(signal, side)
    count = min(len(signal), len(out) - start)
    out[start:start+count] += signal[:count] * volume
    if count != len(signal):
        out[:len(signal)-count] += signal[count:] * volume


def signs():
    for name, notes, step, peak in (
        ("ui_tap", (74,), .06, -15), ("ui_join", (64, 69, 76), .075, -12),
        ("point_won", (69, 76, 78), .094, -12), ("point_lost", (64, 61), .10, -14),
        ("game_won", (62, 69, 73, 76, 78, 81), .123, -10),
    ):
        sustain = .047 if name == "ui_tap" else .16
        out = np.zeros_like(time(len(notes) * step + sustain + .51))
        for i, note in enumerate(notes):
            duration = sustain * (1.64 if i + 1 == len(notes) else 1)
            stamp(out, i*step, voice(note, duration), .86 + i*.05)
        if name == "game_won":
            for note in [50, 57, 61, 66]:
                stamp(out, 0., voice(note, .75, "keys"), .34)
        write(name, out, peak)


def score():
    """West Deck. 16 bars at 100 BPM. Both stems loop at the same sample."""
    rng = generator("west-deck")
    base = np.zeros((round(16 * BAR * RATE), 2))
    lead = np.zeros_like(base)
    t = time(.41)
    kick = fade(np.sin(TAU*(52*t + 1.6*(1-np.exp(-t/.018)))) * np.exp(-t/.084)
                + noise(rng, t, 430, 2100)*.28*np.exp(-t/.003), .001)
    snare = fade(.42*mode(t, 209, .064, .05) + .22*noise(rng, t, 840, 6800)*np.exp(-t/.059), .002)
    hat = fade(noise(rng, t, 5800, 11500) * np.exp(-t/.041), .005)
    click = fade(mode(t, 629, .016) + .46*mode(t, 1642, .009))
    # Dmaj9, C#m7, Bm9, E13. Turn through F#m7 and land on the suspended dominant.
    chords = [
        (38, (54, 57, 61, 64)), (37, (52, 56, 59, 64)),
        (35, (50, 54, 57, 61)), (40, (50, 56, 61, 66)),
        (38, (54, 57, 61, 64)), (42, (52, 57, 61, 68)),
        (35, (50, 54, 57, 61)), (40, (50, 54, 57, 64))
    ]
    motif = [
        [(0.50,69),(.87,73),(1.24,76),(2.25,78),(3.51,76)],
        [(.0,73),(.79,71),(1.25,68),(2.75,64)],
        [(.5,66),(1.27,69),(1.75,73),(2.5,71),(3.25,69)],
        [(0,68),(.76,66),(1.27,64)],
        [(.5,69),(.86,73),(1.25,76),(2.24,78),(3.5,81)],
        [(.0,80),(.75,78),(1.25,76),(2.,73),(3.25,69)],
        [(.0,66),(1.25,64),(1.76,62),(2.5,61)],
        [(0,59),(.77,64),(1.24,66),(2.24,68)]
    ]
    for bar in range(16):
        root, chord = chords[bar % 8]
        at = bar * BAR
        for beat in (0., 1.75, 2.5) if bar % 2 == 0 else (0., 1.5, 2.75):
            stamp(base, at + beat*BEAT, kick, .69)
        for beat in (1.01, 3.01):
            stamp(base, at + beat*BEAT, snare, .38, .05)
            stamp(base, at + beat*BEAT + .014, click, .17, -.23)
        for i in range(16):
            if i % 4 == 0 or (i % 2 and rng.random() > .45): continue
            when = (i*.25 + (.024 if i % 2 else 0)) * BEAT
            stamp(base, at + when, hat, .054 if i % 4 == 2 else .021, rng.uniform(-.6,.6))
        for beat, note, length in ((.04,root,.59), (1.51,root+12,.22), (2.01,root,.32), (2.78,root+7,.23)):
            stamp(base, at + beat*BEAT, voice(note, length, "bass"), .40)
        for j, note in enumerate(chord):
            for beat, length, volume in ((0,.7,.127), (1.78,.29,.088), (3.25,.24,.064)):
                stamp(base, at + beat*BEAT + .011*j, voice(note, length, "keys"), volume, -.47 + .29*j)
            if bar >= 4:
                stamp(base, at + (.75 + j*.51)*BEAT, voice(note+12, .13, "pluck"), .043, .49)
        # Leave space in the first half of the second phrase for a response.
        for i, (beat, note) in enumerate(motif[bar % 8]):
            if 8 <= bar <= 10 and i < 2: continue
            if bar == 15 and i == 3: note = 71
            sound = voice(note, .22 + (.24 if i == 3 else 0.), "pluck" if bar >= 8 else "mallet")
            stamp(lead, at + beat * BEAT, sound, rng.uniform(.6,.92), -.08)
        if bar >= 8:
            for j, note in enumerate(reversed(chord)):
                stamp(lead, at + (2.5 + .27*j)*BEAT, voice(note+12, .26), .26, .48)
    for signal, blend in ((base, .043), (lead, .21)):
        original = signal.copy()
        for beat, amt in ((.75,1.), (1.5, .43), (2.25,.2)):
            signal += np.roll(original[:, ::-1], round(BEAT*beat*RATE), axis=0) * blend * amt
        for i in range(14):
            delay = round((.029 + i * .0187 + rng.uniform(0,.009)) * RATE)
            signal += np.roll(original, delay, axis=0) * blend * .25 * np.exp(-i/8.)
    write("music_base_loop", base, -12, -26)
    write("music_lead_loop", lead, -14, -29)


def build():
    OUT.mkdir(parents=True, exist_ok=True)
    for group, power, variants, peak in (
        ("paddle_soft",.21,4,-9), ("paddle_medium",.57,5,-6), ("paddle_hard",1.,5,-4),
        ("paddle_brush",.35,4,-8), ("table",.55,6,-8), ("net",.23,3,-13), ("floor",.31,4,-12),
    ):
        for index in range(1, variants + 1):
            impact(group, power, index, peak)
    for name, variants, peak in (("step",6,-17), ("squeak",4,-20), ("swish",4,-17)):
        for index in range(1, variants + 1):
            movement(name, index, peak)
    signs()
    coast()
    guests()
    score()
    print("Generated the Solis sound bank in", OUT)


if __name__ == "__main__":
    build()
