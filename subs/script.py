#!/usr/bin/env python3
"""Cutscene subtitles for the Spanish and Portuguese languages.

The US cutscenes are voiced in English on CD audio tracks with no on-screen text.  English lines
were transcribed from the tracks (Whisper medium.en, checked by hand); times are seconds into the
track.  Generates runtime/port_subs.h with the lines and a proportional outline font.

Usage: python3 -I script.py <out header>
"""
import sys
from PIL import Image, ImageDraw, ImageFont

# (track, start, end, english, spanish, portuguese)
S = [
    # ---- track 14: Grandma scolds Rami (story intro)
    (14, 0.24, 3.24, "And what were you doing while they were stealing the key from us?",
     "¿Y qué hacías tú mientras nos robaban la llave?",
     "E o que você estava fazendo enquanto roubavam a nossa chave?"),
    (14, 3.24, 6.0, "You went to get a snack, you fool!",
     "¡Fuiste a buscar algo de comer, tonta!",
     "Você foi fazer um lanche, sua boba!"),
    (14, 6.56, 11.1, "Ow! You don't have to get so upset about a dinky key.",
     "¡Ay! No tienes que enojarte tanto por una llavecita.",
     "Ai! Não precisa ficar tão brava por causa de uma chavinha."),
    (14, 11.24, 13.24, "You don't understand anything.",
     "No entiendes nada.",
     "Você não entende nada."),
    (14, 13.24, 15.24, "It was Dr. Pon who stole it from us.",
     "Fue el Dr. Pon quien nos la robó.",
     "Foi o Dr. Pon quem a roubou de nós."),
    (14, 15.24, 19.24, "A super intelligent raccoon. His IQ is 1400.",
     "Un mapache superinteligente. Su CI es de 1400.",
     "Um guaxinim superinteligente. O QI dele é 1400."),
    (14, 19.24, 22.4, "Can you even guess how important that key is?",
     "¿Tienes idea de lo importante que es esa llave?",
     "Você faz ideia de como essa chave é importante?"),
    (14, 22.6, 24.6, "Well, what is the key for?",
     "Bueno, ¿y para qué sirve la llave?",
     "Bom, e para que serve a chave?"),
    (14, 24.7, 26.9, "It's for the secret treasure.",
     "Es para el tesoro secreto.",
     "É para o tesouro secreto."),
    (14, 27.24, 29.58, "Then what is the secret treasure, Grandma?",
     "¿Y qué es el tesoro secreto, abuela?",
     "E o que é o tesouro secreto, vovó?"),
    (14, 29.58, 31.2, "Don't ask so many questions!",
     "¡No hagas tantas preguntas!",
     "Não faça tantas perguntas!"),
    (14, 31.52, 34.54, "The only thing I remember is...",
     "Lo único que recuerdo es...",
     "A única coisa de que me lembro é..."),
    (14, 34.54, 36.6, "It's called Ark!",
     "¡Se llama el Arca!",
     "Ela se chama Arca!"),
    (14, 36.88, 39.0, "Ark?",
     "¿El Arca?",
     "Arca?"),
    (14, 40.42, 46.0, "Dr. Pon wants to use the Ark to turn this planet into a raccoon world!",
     "¡El Dr. Pon quiere usar el Arca para convertir este planeta en un mundo de mapaches!",
     "O Dr. Pon quer usar a Arca para transformar este planeta num mundo de guaxinins!"),
    (14, 46.44, 48.25, "Hey, why not? Sounds like fun!",
     "Oye, ¿por qué no? ¡Suena divertido!",
     "Ei, por que não? Parece divertido!"),
    (14, 48.32, 49.6, "What a fool you are!",
     "¡Qué tonta eres!",
     "Como você é boba!"),
    (14, 49.7, 51.9, "It was totally your fault, you know that!",
     "¡Fue toda tu culpa, que lo sepas!",
     "A culpa foi toda sua, sabia?"),
    (14, 52.26, 53.78, "You really should...",
     "De verdad deberías...",
     "Você realmente devia..."),
    (14, 53.78, 55.6, "I guess you'll never learn.",
     "Supongo que nunca aprenderás.",
     "Acho que você nunca vai aprender."),
    (14, 55.92, 58.4, "Well listen, Rami,",
     "Bueno, escucha, Rami:",
     "Bem, escute, Rami:"),
    (14, 58.4, 61.0, "until you get that key back, you will get no food!",
     "¡hasta que recuperes esa llave, no comerás nada!",
     "até recuperar aquela chave, você fica sem comida!"),
    (14, 61.02, 64.5, "That's right, no key, no dinner.",
     "Así es: sin llave, no hay cena.",
     "Isso mesmo: sem chave, sem jantar."),
    (14, 64.5, 68.4, "You better hurry and chase them down.",
     "Más vale que te des prisa y los persigas.",
     "É melhor você correr atrás deles."),
    (14, 69.12, 72.7, "I hate this. Hey Spot, we gotta go.",
     "Odio esto. Oye, Spot, tenemos que irnos.",
     "Odeio isso. Ei, Spot, temos que ir."),
    (14, 73.64, 77.2, "Spot? Are you still sleeping? Wake up!",
     "¿Spot? ¿Sigues durmiendo? ¡Despierta!",
     "Spot? Ainda está dormindo? Acorda!"),
    # ---- track 15: the US Navy
    (15, 0.0, 6.0, "Hello. Testing. One, two, three. Testing.",
     "Hola. Probando. Uno, dos, tres. Probando.",
     "Alô. Testando. Um, dois, três. Testando."),
    (15, 7.46, 9.9, "Oh, no. What is that?",
     "Oh, no. ¿Qué es eso?",
     "Ah, não. O que é aquilo?"),
    (15, 11.86, 16.0, "Attention. Attention. You up there on the dragon.",
     "Atención. Atención. Tú, la que va en el dragón.",
     "Atenção. Atenção. Você aí em cima do dragão."),
    (15, 16.0, 19.0, "Turn around and go home.",
     "Da la vuelta y vete a casa.",
     "Dê meia-volta e vá para casa."),
    (15, 19.0, 23.0, "Hey, you don't want to take on the U.S. Navy, do you?",
     "Oye, no querrás enfrentarte a la Marina de EE. UU., ¿verdad?",
     "Ei, você não quer enfrentar a Marinha dos EUA, quer?"),
    (15, 23.0, 26.5, "Go home, kid, before you get hurt.",
     "Vete a casa, niña, antes de que salgas herida.",
     "Vá para casa, garota, antes que se machuque."),
    (15, 35.98, 38.98, "Think you can beat me with that toy ship?",
     "¿Crees que puedes vencerme con ese barco de juguete?",
     "Acha que pode me vencer com esse navio de brinquedo?"),
    (15, 38.98, 41.0, "You got a lot to learn!",
     "¡Te queda mucho por aprender!",
     "Você tem muito a aprender!"),
    # ---- track 16: Dr. Pon and the Ark
    (16, 0.14, 3.9, "Too bad. This is mine now.",
     "Qué lástima. Ahora es mío.",
     "Que pena. Agora é meu."),
    (16, 4.32, 10.5, "So this is the Ark? What do you want with this?",
     "¿Así que esta es el Arca? ¿Qué quieres hacer con ella?",
     "Então esta é a Arca? O que você quer com ela?"),
    (16, 10.86, 15.26, "You don't even know, do you? This Ark is a bionics factory.",
     "Ni siquiera lo sabes, ¿verdad? Esta Arca es una fábrica biónica.",
     "Você nem sabe, não é? Esta Arca é uma fábrica biônica."),
    (16, 15.26, 23.4, "It contains state-of-the-art bioengineering technology with which you can create any kind of life form.",
     "Contiene tecnología de bioingeniería de vanguardia con la que se puede crear cualquier forma de vida.",
     "Ela contém tecnologia de bioengenharia de ponta capaz de criar qualquer forma de vida."),
    (16, 23.72, 24.3, "Huh?", "¿Eh?", "Hã?"),
    (16, 24.3, 31.6, "Long, long ago, your ancestors came from a faraway planet in this ship.",
     "Hace mucho, mucho tiempo, tus ancestros llegaron en esta nave desde un planeta lejano.",
     "Há muito, muito tempo, seus ancestrais vieram de um planeta distante nesta nave."),
    (16, 31.92, 36.6, "And the ship carried the cells of all kinds of creatures from their homeworld.",
     "Y la nave transportaba células de todo tipo de criaturas de su mundo natal.",
     "E a nave trazia células de todo tipo de criatura do planeta natal deles."),
    (16, 36.9, 40.6, "Huh? I have no idea what he's talking about. Do you, Spot?",
     "¿Eh? No tengo ni idea de qué está hablando. ¿Y tú, Spot?",
     "Hã? Não faço ideia do que ele está falando. E você, Spot?"),
    (16, 40.78, 41.4, "Nah.", "Nah.", "Nã."),
    (16, 41.74, 48.54, "When your ancestors arrived, the only life forms here were microscopic blobs of protoplasm.",
     "Cuando llegaron tus ancestros, las únicas formas de vida aquí eran masas microscópicas de protoplasma.",
     "Quando seus ancestrais chegaram, as únicas formas de vida aqui eram gotas microscópicas de protoplasma."),
    (16, 48.54, 57.8, "But using cellular material from the Ark, they created a whole new breed of creatures and filled your planet with them.",
     "Pero con material celular del Arca crearon una nueva raza de criaturas y llenaron tu planeta con ellas.",
     "Mas, usando material celular da Arca, criaram uma nova raça de criaturas e encheram seu planeta com elas."),
    (16, 58.28, 60.2, "But nobody knew what their reasons were.",
     "Pero nadie supo cuáles eran sus motivos.",
     "Mas ninguém sabia quais eram os motivos deles."),
    (16, 60.64, 63.6, "Boring! Hey, let's do something fun!",
     "¡Qué aburrido! ¡Oye, hagamos algo divertido!",
     "Que chato! Ei, vamos fazer algo divertido!"),
    (16, 63.92, 64.6, "Yeah!", "¡Sí!", "É!"),
    (16, 64.74, 68.1, "You see, I am one of the species they created.",
     "Verás, yo soy una de las especies que crearon.",
     "Veja bem, eu sou uma das espécies que eles criaram."),
    (16, 68.3, 74.18, "I may look like a raccoon, but my brain is much bigger than that of a mere human.",
     "Puede que parezca un mapache, pero mi cerebro es mucho más grande que el de un simple humano.",
     "Posso parecer um guaxinim, mas meu cérebro é muito maior que o de um mero humano."),
    (16, 74.18, 78.4, "By using my super intelligence and the materials in this Ark,",
     "Usando mi superinteligencia y los materiales de esta Arca,",
     "Usando minha superinteligência e os materiais desta Arca,"),
    (16, 78.62, 83.6, "I will turn the Earth into a world ruled by raccoons.",
     "convertiré la Tierra en un mundo gobernado por mapaches.",
     "vou transformar a Terra num mundo governado por guaxinins."),
    (16, 83.66, 84.8, "Like me.", "Como yo.", "Como eu."),
    (16, 85.8, 87.4, "You're funny, Spot.", "Qué gracioso eres, Spot.", "Você é engraçado, Spot."),
    (16, 88.08, 88.8, "Nah.", "Nah.", "Nã."),
    (16, 90.14, 94.0, "Hey, you don't understand at all what I'm talking about, do you?",
     "Oye, no entiendes nada de lo que digo, ¿verdad?",
     "Ei, você não entende nada do que estou falando, não é?"),
    (16, 94.1, 94.9, "Nope.", "No.", "Não."),
    (16, 96.06, 97.9, "This is a waste of time.",
     "Esto es una pérdida de tiempo.",
     "Isto é perda de tempo."),
    (16, 98.04, 100.3, "OK, let's start with you two then.",
     "Muy bien, empecemos con ustedes dos.",
     "Muito bem, vamos começar com vocês dois."),
    (16, 100.86, 101.6, "Whoa!", "¡Uaah!", "Uou!"),
    (16, 102.04, 103.1, "What's the matter?", "¿Qué pasa?", "O que houve?"),
    (16, 103.3, 103.9, "Cool.", "Genial.", "Legal."),
    (16, 103.9, 106.4, "The Ark is sliding off the cliff!",
     "¡El Arca se está cayendo por el acantilado!",
     "A Arca está escorregando do penhasco!"),
    (16, 106.48, 108.6, "Spot! Follow the Ark!", "¡Spot! ¡Sigue al Arca!", "Spot! Siga a Arca!"),
    (16, 109.61, 111.0, "He can't get the key!", "¡No dejes que se lleve la llave!", "Ele não pode ficar com a chave!"),
]

# ---- opening FMV narration (PCM audio, not a CD track): "track" 100, seconds from the FMV's start.
# Narration, then character dialogue (Dr. Pon, Rami, Grandma) over the 186 s movie.
S += [
    (100, 1.5, 6.7, "In the eighth year of the Keio era, Japan neared the end of its feudal period.",
     "En el octavo año de la era Keio, Japón se acercaba al final de su período feudal.",
     "No oitavo ano da era Keio, o Japão se aproximava do fim de seu período feudal."),
    (100, 6.9, 13.6, "The shogunate, facing an uprising by the anti-government movement, asked France for military help in order to suppress the rebellion.",
     "El shogunato, ante un levantamiento del movimiento antigubernamental, pidió ayuda militar a Francia para sofocar la rebelión.",
     "O xogunato, diante de uma revolta do movimento antigoverno, pediu ajuda militar à França para reprimir a rebelião."),
    (100, 13.7, 19.3, "As the French were unwilling to assist, the government turned to the American delegation that was visiting Japan at the time",
     "Como los franceses no quisieron ayudar, el gobierno recurrió a la delegación estadounidense que visitaba Japón en ese momento",
     "Como os franceses não quiseram ajudar, o governo recorreu à delegação americana que visitava o Japão na época"),
    (100, 19.3, 21.5, "to negotiate the Japan-U.S. peace treaty.",
     "para negociar el tratado de paz entre Japón y EE. UU.",
     "para negociar o tratado de paz entre Japão e EUA."),
    (100, 21.6, 26.9, "You see, America was known as the country which had established a unique scientific technology",
     "Verás, Estados Unidos era conocido como el país que había creado una tecnología científica única",
     "Veja, os Estados Unidos eram conhecidos como o país que havia criado uma tecnologia científica única"),
    (100, 26.9, 30.9, "by combining its native Indian shamanism with alchemy from Europe.",
     "combinando el chamanismo de sus pueblos nativos con la alquimia de Europa.",
     "combinando o xamanismo de seus povos nativos com a alquimia da Europa."),
    (100, 31.0, 34.5, "It was the utilization of this science which had allowed an infant nation",
     "Fue el uso de esta ciencia lo que permitió a una nación recién nacida",
     "Foi o uso dessa ciência que permitiu a uma nação recém-nascida"),
    (100, 34.5, 38.6, "to grow into a military giant within only one century.",
     "convertirse en un gigante militar en solo un siglo.",
     "se tornar um gigante militar em apenas um século."),
    (100, 38.8, 43.6, "The American delegation's military entourage, with its 20-gun mechanized unit,",
     "La escolta militar de la delegación estadounidense, con su unidad mecanizada de 20 cañones,",
     "A escolta militar da delegação americana, com sua unidade mecanizada de 20 canhões,"),
    (100, 43.6, 47.8, "was powerful enough to defeat three major armies of the anti-government forces in less than two weeks.",
     "tenía poder suficiente para derrotar a tres grandes ejércitos de las fuerzas antigubernamentales en menos de dos semanas.",
     "era poderosa o bastante para derrotar três grandes exércitos das forças antigoverno em menos de duas semanas."),
    (100, 50.7, 56.6, "As a result of this military intervention, as well as the peace treaty with America, forced upon the shogunate by these circumstances,",
     "Como resultado de esta intervención militar y del tratado de paz con Estados Unidos, impuesto al shogunato por estas circunstancias,",
     "Como resultado dessa intervenção militar e do tratado de paz com os Estados Unidos, imposto ao xogunato por essas circunstâncias,"),
    (100, 56.6, 62.0, "Japan moved ever closer to becoming America's protectorate.",
     "Japón estaba cada vez más cerca de convertirse en un protectorado de Estados Unidos.",
     "o Japão ficava cada vez mais perto de se tornar um protetorado dos Estados Unidos."),
    (100, 67.6, 72.4, "Unrelated to these historical proceedings, deep in a mountain north of the capital city",
     "Ajenos a estos acontecimientos históricos, en lo profundo de una montaña al norte de la capital,",
     "Alheios a esses acontecimentos históricos, no interior de uma montanha ao norte da capital,"),
    (100, 72.4, 77.3, "lived the descendants of the ancient gods, protecting their ancestors' secret treasure.",
     "vivían los descendientes de los antiguos dioses, protegiendo el tesoro secreto de sus antepasados.",
     "viviam os descendentes dos antigos deuses, protegendo o tesouro secreto de seus ancestrais."),
    (100, 77.8, 79.9, "Down through the ages, their numbers had dwindled.",
     "Con el paso de los siglos, su número había disminuido.",
     "Com o passar dos séculos, seu número havia diminuído."),
    (100, 80.1, 83.7, "Now there remained only an old couple and their granddaughter, Rami.",
     "Ahora solo quedaban una pareja de ancianos y su nieta, Rami.",
     "Agora restavam apenas um casal de idosos e sua neta, Rami."),
    (100, 83.9, 87.6, "They alone kept watch over the treasure of the ancient gods.",
     "Solo ellos custodiaban el tesoro de los antiguos dioses.",
     "Só eles vigiavam o tesouro dos antigos deuses."),
    (100, 103.0, 108.5, "That night, a flying wooden ship appeared suddenly from the sky and attacked.",
     "Esa noche, un barco volador de madera apareció de repente en el cielo y atacó.",
     "Naquela noite, um navio voador de madeira surgiu de repente no céu e atacou."),
    (100, 141.2, 145.0, "It was Dr. Pon who had attacked and stolen the key to the secret treasure.",
     "Fue el Dr. Pon quien atacó y robó la llave del tesoro secreto.",
     "Foi o Dr. Pon quem atacou e roubou a chave do tesouro secreto."),
    (100, 145.2, 146.1, "Good work!", "¡Buen trabajo!", "Bom trabalho!"),
    (100, 146.3, 149.6, "At last, this key is mine!", "¡Por fin, esta llave es mía!", "Finalmente, esta chave é minha!"),
    (100, 153.9, 155.9, "And I wasn't there to stop them!",
     "¡Y yo no estaba allí para detenerlos!",
     "E eu não estava lá para impedi-los!"),
    (100, 156.0, 157.7, "I hate this!", "¡Odio esto!", "Odeio isso!"),
    (100, 157.9, 160.8, "Hyper Cutie Bunny Change!", "¡Hyper Cutie Bunny Change!", "Hyper Cutie Bunny Change!"),
    (100, 163.7, 164.4, "Huh?", "¿Eh?", "Hã?"),
    (100, 164.6, 166.4, "Rami, where have you been?", "Rami, ¿dónde estabas?", "Rami, onde você estava?"),
    (100, 167.2, 173.3, "Well, I got hungry, so I went to the mini mart to get something to eat.",
     "Bueno, me dio hambre, así que fui a la tienda a buscar algo de comer.",
     "Bem, fiquei com fome, então fui à loja de conveniência comprar algo para comer."),
    (100, 173.8, 177.4, "At first I thought I wanted a burger, but then...",
     "Al principio pensé en una hamburguesa, pero luego...",
     "No começo pensei em um hambúrguer, mas depois..."),
    (100, 177.6, 179.3, "You were supposed to be guarding the key!",
     "¡Se suponía que debías vigilar la llave!",
     "Você devia estar vigiando a chave!"),
    (100, 179.5, 181.4, "Shame on you, in front of our ancestors!",
     "¡Qué vergüenza, ante nuestros antepasados!",
     "Que vergonha, diante dos nossos ancestrais!"),
    (100, 181.5, 184.6, "Shame! Shame! Shame on you...",
     "¡Qué vergüenza! ¡Qué vergüenza!...",
     "Que vergonha! Que vergonha!..."),
]

# chapter announcements: track -> (number, english title, spanish title, portuguese title)
CH = {
    17: (1, "Dr. Pon's ship attacks!", "¡Ataca la nave del Dr. Pon!", "A nave do Dr. Pon ataca!"),
    18: (2, "Follow the river!", "¡Sigue el río!", "Siga o rio!"),
    19: (3, "Inside the silent castle city.", "Dentro de la silenciosa ciudad castillo.", "Dentro da silenciosa cidade-castelo."),
    20: (4, "Another ambush!", "¡Otra emboscada!", "Outra emboscada!"),
    21: (5, "The battle at Mount Ararat.", "La batalla del monte Ararat.", "A batalha do monte Ararat."),
    22: (6, "The Caspian Sea confrontation.", "Enfrentamiento en el mar Caspio.", "Confronto no mar Cáspio."),
    23: (7, "Legacy of the gods.", "El legado de los dioses.", "O legado dos deuses."),
}
for t, (n, en, es, pt) in CH.items():
    S.append((t, 0.0, 3.8, f"Coming up next, Keio Flying Squadron, Chapter {n}.",
              f"A continuación: Keio Flying Squadron, capítulo {n}.",
              f"A seguir: Keio Flying Squadron, capítulo {n}."))
    S.append((t, 3.8, 8.0, en + " Push start!", es + " ¡Pulsa Start!", pt + " Aperte Start!"))

# ------------------------------------------------------------------ font
FONT = '/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed-Bold.ttf'
f = ImageFont.truetype(FONT, 11)


def lines_needed(t, maxw=240):
    n, cur = 1, ''
    for w in t.split(' '):
        cand = (cur + ' ' + w).strip()
        if f.getlength(cand) > maxw and cur:
            n, cur = n + 1, w
        else:
            cur = cand
    return n


def split_mid(t):
    """split at the clause boundary (comma etc.) nearest the middle, else at the middle space"""
    words = t.split(' ')
    best, bd = None, 1e9
    for i in range(1, len(words)):
        pos = len(' '.join(words[:i]))
        d = abs(pos - len(t) / 2) - (len(t) * 0.2 if words[i - 1][-1] in ',;:' else 0)
        if d < bd:
            best, bd = i, d
    return ' '.join(words[:best]), ' '.join(words[best:])


out_lines = []
for r in S:
    t, st, en = r[0], r[1], r[2]
    if max(lines_needed(x) for x in r[3:]) <= 2:
        out_lines.append(r)
        continue
    parts = [split_mid(x) for x in r[3:]]
    frac = len(parts[0][0]) / len(r[3])
    mid = round(st + (en - st) * frac, 2)
    out_lines.append((t, st, mid) + tuple(a for a, b in parts))
    out_lines.append((t, mid, en) + tuple(b for a, b in parts))
S = sorted(out_lines, key=lambda r: (r[0], r[1]))
for r in S:
    if max(lines_needed(x) for x in r[3:]) > 2:
        print('still long:', r[3])
chars = sorted(set(c for r in S for c in (r[3] + r[4] + r[5])) | set(map(chr, range(32, 127))))
H = 14
asc = max(f.getbbox(c)[3] for c in 'ÁÉÍÓÚÃÕÊ') if True else 0
glyphs = []
for c in chars:
    if c == ' ':
        glyphs.append((ord(c), 3, [0] * H))
        continue
    bb = f.getbbox(c)
    w = max(1, bb[2] - min(bb[0], 0))
    im = Image.new('L', (w + 2, H + 4), 0)
    ImageDraw.Draw(im).text((-min(bb[0], 0), 1), c, font=f, fill=255)
    rows = []
    for y in range(H):
        m = 0
        for x in range(w):
            if im.getpixel((x, y)) >= 110:
                m |= 1 << x
        rows.append(m)
    adv = int(round(f.getlength(c)))
    glyphs.append((ord(c), max(adv, w), rows))

def esc(s):
    return s.replace('\\', '\\\\').replace('"', '\\"')

out = ['/* generated by subs/script.py - do not edit */', '#pragma once', '#include <stdint.h>', '',
       '#define SUB_H %d' % H,
       'typedef struct { uint16_t ch; uint8_t adv; uint16_t rows[SUB_H]; } SubGlyph;',
       'typedef struct { uint8_t track; uint32_t start_ms, end_ms; const char *txt[3]; } SubLine;',
       'static const SubGlyph sub_glyphs[] = {']
for cp, adv, rows in glyphs:
    out.append('  {0x%04x, %d, {%s}},' % (cp, adv, ','.join(str(r) for r in rows)))
out.append('};')
out.append('static const SubLine sub_lines[] = {')
for t, s, e, en, es, pt in S:
    out.append('  {%d, %d, %d, {"%s", "%s", "%s"}},' % (t, int(s * 1000), int(e * 1000), esc(en), esc(es), esc(pt)))
out.append('};')
open(sys.argv[1], 'w').write('\n'.join(out) + '\n')
print(len(S), 'lines,', len(glyphs), 'glyphs')
