static NSImage *BroadcastIcon(void) {
 NSImage *icon=[[[NSImage alloc] initWithSize:NSMakeSize(18,18)] autorelease];
 [icon lockFocus];
 [[NSColor blackColor] set];
 for(int i=0;i<3;i++){
   NSBezierPath *arc=[NSBezierPath bezierPath];
   [arc appendBezierPathWithArcWithCenter:NSMakePoint(9,9.5) radius:7.7-i*2.4 startAngle:-46 endAngle:226];
   [arc setLineWidth:1.25];[arc stroke];
 }
 NSBezierPath *triangle=[NSBezierPath bezierPath];
 [triangle moveToPoint:NSMakePoint(9,7.5)];[triangle lineToPoint:NSMakePoint(3.4,0.7)];
 [triangle lineToPoint:NSMakePoint(14.6,0.7)];[triangle closePath];[triangle fill];
 [icon unlockFocus];[icon setTemplate:YES];return icon;
}
