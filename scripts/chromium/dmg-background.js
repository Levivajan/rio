// Draws Rio.dmg's install window background: paper #F4F1EA, the line "Drag Rio into your Applications folder"
// in ink #141414 at 70 percent in macOS's serif (New York), and a thin arrow from the app's spot to the Applications
// link's. The spots match dmg-settings.py. AppKit only, through JXA: no Finder, no window.
// Usage: osascript -l JavaScript dmg-background.js <out.png> <scale 1|2>
/* global ObjC, $ */
/* eslint-disable @typescript-eslint/no-unused-expressions -- JXA calls a method without arguments by reading it */
ObjC.import('AppKit')

// eslint-disable-next-line @typescript-eslint/no-unused-vars -- osascript calls run(argv)
function run(argv) {
  const out = argv[0]
  const scale = Number(argv[1])
  if (!out || !(scale === 1 || scale === 2)) throw new Error('usage: dmg-background.js <out.png> <1|2>')
  const W = 640
  const H = 400
  const rep = $.NSBitmapImageRep.alloc.initWithBitmapDataPlanesPixelsWidePixelsHighBitsPerSampleSamplesPerPixelHasAlphaIsPlanarColorSpaceNameBytesPerRowBitsPerPixel(
    null, W * scale, H * scale, 8, 4, true, false, $.NSDeviceRGBColorSpace, 0, 0)
  rep.setSize($.NSMakeSize(W, H))
  const ctx = $.NSGraphicsContext.graphicsContextWithBitmapImageRep(rep)
  $.NSGraphicsContext.saveGraphicsState
  $.NSGraphicsContext.setCurrentContext(ctx)
  // AppKit's origin is the bottom left; y below is measured from the top, as Finder's icon positions are.
  const rgb = (hex, alpha) => $.NSColor.colorWithSRGBRedGreenBlueAlpha(((hex >> 16) & 255) / 255, ((hex >> 8) & 255) / 255, (hex & 255) / 255, alpha)
  rgb(0xf4f1ea, 1).setFill
  $.NSRectFill($.NSMakeRect(0, 0, W, H))

  const base = $.NSFont.systemFontOfSizeWeight(28, 0)
  const serifDescriptor = base.fontDescriptor.fontDescriptorWithDesign($.NSFontDescriptorSystemDesignSerif)
  const font = (serifDescriptor && $.NSFont.fontWithDescriptorSize(serifDescriptor, 28)) || $.NSFont.fontWithNameSize('Georgia', 28)
  const ink = rgb(0x141414, 0.7)
  const attrs = $.NSMutableDictionary.dictionary
  attrs.setObjectForKey(font, $.NSFontAttributeName)
  attrs.setObjectForKey(ink, $.NSForegroundColorAttributeName)
  const text = $('Drag Rio into your Applications folder')
  const size = text.sizeWithAttributes(attrs)
  text.drawAtPointWithAttributes($.NSMakePoint((W - size.width) / 2, H - 64 - size.height), attrs)

  // The arrow between the icon spots (centers at x 160 and 480, y 210 from the top), clear of the 128 pt icons.
  const y = H - 210
  ink.setStroke
  const line = $.NSBezierPath.bezierPath
  line.setLineWidth(1.5)
  line.setLineCapStyle($.NSLineCapStyleRound)
  line.setLineJoinStyle($.NSLineJoinStyleRound)
  line.moveToPoint($.NSMakePoint(250, y))
  line.lineToPoint($.NSMakePoint(390, y))
  line.moveToPoint($.NSMakePoint(380, y + 8))
  line.lineToPoint($.NSMakePoint(390, y))
  line.lineToPoint($.NSMakePoint(380, y - 8))
  line.stroke

  $.NSGraphicsContext.restoreGraphicsState
  const png = rep.representationUsingTypeProperties($.NSBitmapImageFileTypePNG, $.NSDictionary.dictionary)
  if (!png.writeToFileAtomically($(out), true)) throw new Error('cannot write ' + out)
}
