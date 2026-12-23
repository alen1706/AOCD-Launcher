# Third-party notices

ANTI OCD includes the following software. Their licenses are reproduced below.

## Dear ImGui

<https://github.com/ocornut/imgui>

One small change by ANTI OCD: `imgui_widgets.cpp` has two hooks (`GImButtonFrameHook`, `GImButtonLabelHook`) so the app can draw buttons of its own (game designs).

```
The MIT License (MIT)

Copyright (c) 2014-2025 Omar Cornut

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

```

## nlohmann/json

<https://github.com/nlohmann/json>

```
MIT License 

Copyright (c) 2013-2022 Niels Lohmann

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

```

## miniz

<https://github.com/richgel999/miniz>

```
Copyright 2013-2014 RAD Game Tools and Valve Software
Copyright 2010-2014 Rich Geldreich and Tenacious Software LLC

All Rights Reserved.

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.

```

## LimebrellaSharp (ported to C++ in src/lime_decrypt.h)

<https://github.com/mi5hmash/LimebrellaSharp>

```
MIT License

Copyright (c) 2026 Michał Gębicki

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.

```

## Popup fonts (res/fonts)

The decorated achievement popups use fonts made from Fredoka, Baloo 2, Dela Gothic One, Zen Maru Gothic and Pacifico (and Mochiy Pop One inside the pictures in res/pop), all under the SIL Open Font License 1.1. They are cut down to Latin characters and renamed ("AOCD …"), as the licence asks for modified versions. Copyright lines and the full licence: `res/fonts/OFL.txt`.

## Game design typefaces (res/dfonts)

Open-licence typefaces bundled for the game designs. Each is a **modified version** (a single weight made from the variable font where needed, trimmed to Latin characters, hinting removed) and so carries a new name, as the SIL Open Font License asks. Each is used under the **SIL Open Font License 1.1**; the full licence for each family is in `res/dfonts/licenses/`.

- `AOCDHeavyCond.ttf` — based on **Anton**. Copyright 2020 The Anton Project Authors (https://github.com/googlefonts/AntonFont.git)
- `AOCDComic.ttf` — based on **Bangers**. Copyright 2010 The Bangers Project Authors (https://github.com/googlefonts/bangers)
- `AOCDGrotesk.ttf`, `AOCDGroteskSemi.ttf` — based on **Barlow**. Copyright 2017 The Barlow Project Authors (https://github.com/jpt/barlow)
- `AOCDCondensed.ttf`, `AOCDCondensedSemi.ttf` — based on **Barlow Condensed**. Copyright 2017 The Barlow Project Authors (https://github.com/jpt/barlow)
- `AOCDPoster.ttf` — based on **Bebas Neue**. Copyright © 2010 by Dharma Type.
- `AOCDRoman.ttf` — based on **Cinzel**. Copyright 2020 The Cinzel Project Authors (https://github.com/NDISCOVER/Cinzel)
- `AOCDGaramond.ttf`, `AOCDGaramondBold.ttf` — based on **Cormorant Garamond**. Copyright 2015 the Cormorant Project Authors (github.com/CatharsisFonts/Cormorant)
- `AOCDBook.ttf`, `AOCDBookSemi.ttf` — based on **Crimson Text**. Copyright 2010 The Crimson Text Project Authors (https://github.com/googlefonts/Crimson)
- `AOCDOldstyle.ttf`, `AOCDOldstyleSemi.ttf` — based on **EB Garamond**. Copyright 2017 The EB Garamond Project Authors (https://github.com/octaviopardo/EBGaramond12)
- `AOCDClassic.ttf` — based on **Marcellus**. Copyright (c) 2012, Brian J. Bonislawsky DBA Astigmatic (AOETI) (astigma@astigmatic.com), with Reserved Font Names "Marcellus"
- `AOCDGeo.ttf`, `AOCDGeoLight.ttf`, `AOCDGeoSemi.ttf` — based on **Montserrat**. Copyright 2024 The Montserrat.Git Project Authors (https://github.com/JulietaUla/Montserrat.git)
- `AOCDGothic.ttf`, `AOCDGothicSemi.ttf` — based on **Oswald**. Copyright 2016 The Oswald Project Authors (https://github.com/googlefonts/OswaldFont)
- `AOCDPixel.ttf` — based on **Press Start 2P**. Copyright 2012 The Press Start 2P Project Authors (cody@zone38.net), with Reserved Font Name "Press Start 2P".
- `AOCDSquare.ttf` — based on **Russo One**. Copyright (c) 2011-2012, Jovanny Lemonad (jovanny.ru), with Reserved Font Name "Russo"
- `AOCDWestern.ttf` — based on **Rye**. Copyright (c) 2011 by Sorkin Type Co (www.sorkintype.com),
- `AOCDTech.ttf`, `AOCDTechSemi.ttf`, `AOCDTechBold.ttf` — based on **Titillium Web**. Copyright (c) 2009-2011 by Accademia di Belle Arti di Urbino and students of MA course of Visual design. Some rights reserved.
- `AOCDTerminal.ttf` — based on **VT323**. Copyright 2011, The VT323 Project Authors (peter.hull@oikoi.com)
