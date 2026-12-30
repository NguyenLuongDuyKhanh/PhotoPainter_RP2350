/*****************************************************************************
* | File      	:	Debug.h
* | Author      :   Waveshare team
* | Function    :	debug with printf
* | Info        :
*   Image scanning
*      Please use progressive scanning to generate images or fonts
*----------------
* |	This version:   V2.0
* | Date        :   2018-10-30
* | Info        :   
*   1.USE_DEBUG -> DEBUG, If you need to see the debug information, 
*    clear the execution: make DEBUG=-DDEBUG
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documnetation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to  whom the Software is
# furished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS OR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.
#

******************************************************************************/
/**
 * @file Debug.h
 * @brief Conditional debug-print macro for the Waveshare e-paper driver layer.
 *
 * @details
 * Wraps the project logger so that driver-level trace output can be compiled
 * in or out without touching call sites.  When the pre-processor symbol
 * @c DEBUG is defined and non-zero, @c Debug() expands to @c LOG_DEBUG() from
 * @c log.h.  When @c DEBUG is absent or zero the macro expands to nothing, so
 * the call and its arguments are removed entirely by the compiler.
 *
 * Usage:
 * @code
 * Debug("EPD reset, waited %d ms\n", wait_ms);
 * @endcode
 *
 * @note Define @c DEBUG on the compiler command line (@c -DDEBUG=1) or via
 *       CMake to enable output.  Leaving it undefined produces no overhead.
 *
 * @see log.h for the underlying @c LOG_DEBUG implementation.
 */
#ifndef __DEBUG_H
#define __DEBUG_H

#include "log.h"

/**
 * @brief Emit a debug message when DEBUG is enabled.
 *
 * Expands to @c LOG_DEBUG(__info, ...) when @c DEBUG is non-zero, and to
 * nothing otherwise.  The macro accepts a printf-style format string and
 * optional arguments identical to those accepted by @c LOG_DEBUG.
 *
 * @param __info  printf-style format string literal.
 * @param ...     Optional format arguments.
 *
 * @note Not safe to call from an ISR context because @c LOG_DEBUG may use
 *       @c printf which calls @c stdio, which is not ISR-safe on the RP2350.
 */
#if DEBUG
	#define Debug(__info,...) LOG_DEBUG(__info,##__VA_ARGS__)
#else
	#define Debug(__info,...)  
#endif

#endif

