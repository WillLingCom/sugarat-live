/* macOS: exercise the embedded QR encoder and decode the resulting raster
 * in memory using Vision. This test has no network or device access. */
#import <Foundation/Foundation.h>
#import <Vision/Vision.h>
#include <assert.h>
#include "qr_raster.h"
int main(void) {
 @autoreleasepool {
    for (NSString *host in @[@"10.0.0.1",@"192.168.100.101",@"172.16.1.12"]) {
        NSString *url=[NSString stringWithFormat:@"https://%@/#0123456789abcdef0123456789abcdef",host];
        uint8_t pixels[220*220];
        qr_raster(url.UTF8String,pixels);
        NSData *raster=[NSData dataWithBytes:pixels length:sizeof(pixels)];
        CGColorSpaceRef cs=CGColorSpaceCreateDeviceGray();
        CGDataProviderRef provider=CGDataProviderCreateWithCFData((__bridge CFDataRef)raster);
        CGImageRef image=CGImageCreate(220,220,8,8,220,cs,(CGBitmapInfo)kCGImageAlphaNone,provider,NULL,false,kCGRenderingIntentDefault);
        CGColorSpaceRelease(cs);
        CGDataProviderRelease(provider);
        VNDetectBarcodesRequest *request=[[VNDetectBarcodesRequest alloc] init];
        request.symbologies=@[VNBarcodeSymbologyQR];
        request.usesCPUOnly=YES;
        VNImageRequestHandler *handler=[[VNImageRequestHandler alloc] initWithCGImage:image options:@{}];
        NSError *error=nil;
        BOOL success=[handler performRequests:@[request] error:&error];
        CGImageRelease(image);
        if (!success || request.results.count!=1) {NSLog(@"QR read failed: %@",error);return 1;}
        VNBarcodeObservation *hit=request.results[0];
        assert([hit.payloadStringValue isEqualToString:url]);
    }
    puts("3 offline QR round trips passed");
 }
 return 0;
}
